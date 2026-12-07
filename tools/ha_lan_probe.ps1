<#
.SYNOPSIS
  Probe Home Assistant LAN ports. Core UI may be :80 or :8123 (see `ha core info` → port).
.EXAMPLE
  .\ha_lan_probe.ps1
  .\ha_lan_probe.ps1 -Watch -IntervalSec 10
#>
param(
  [string]$HaHost = "192.168.35.57",
  [string[]]$AlsoTry = @("192.168.35.46", "192.168.3.136"),
  [switch]$Watch,
  [int]$IntervalSec = 10,
  [int]$ConnectMs = 2500
)

function Test-TcpOpen([string]$HostName, [int]$Port, [int]$TimeoutMs) {
  $tcp = [System.Net.Sockets.TcpClient]::new()
  try {
    $iar = $tcp.BeginConnect($HostName, $Port, $null, $null)
    if (-not $iar.AsyncWaitHandle.WaitOne($TimeoutMs, $false)) {
      return @{ Ok = $false; Mode = "TIMEOUT" }
    }
    try { $tcp.EndConnect($iar) } catch {
      return @{ Ok = $false; Mode = "REFUSED_OR_RST" }
    }
    if ($tcp.Connected) { return @{ Ok = $true; Mode = "OPEN" } }
    return @{ Ok = $false; Mode = "FAIL" }
  } finally {
    $tcp.Close()
  }
}

function Invoke-ProbeOnce {
  $ports = @(
    @{ Name = "HA-UI-80";   Port = 80;   Need = "browser" },
    @{ Name = "HA-UI-8123"; Port = 8123; Need = "browser-alt" },
    @{ Name = "Observer";   Port = 4357; Need = "supervisor" },
    @{ Name = "MQTT";       Port = 1883; Need = "panel" },
    @{ Name = "MQTT-TLS";   Port = 8883; Need = "optional" }
  )

  Write-Host ("==== {0:HH:mm:ss}  target={1} ====" -f (Get-Date), $HaHost)
  $ping = Test-Connection -ComputerName $HaHost -Count 1 -Quiet -ErrorAction SilentlyContinue
  Write-Host ("  ping     {0}" -f ($(if ($ping) { "OK" } else { "FAIL" })))

  $ui80 = $false
  $ui8123 = $false
  $mqttOk = $false
  foreach ($p in $ports) {
    $r = Test-TcpOpen $HaHost $p.Port $ConnectMs
    $mark = if ($r.Ok) { "OK  " } else { "FAIL" }
    Write-Host ("  :{0,-5} {1}  {2,-16}  ({3})" -f $p.Port, $mark, $r.Mode, $p.Name)
    if ($p.Port -eq 80) { $ui80 = $r.Ok }
    if ($p.Port -eq 8123) { $ui8123 = $r.Ok }
    if ($p.Port -eq 1883) { $mqttOk = $r.Ok }
  }

  $coreOk = $ui80 -or $ui8123
  $uiUrl = if ($ui80) { "http://$HaHost/" } elseif ($ui8123) { "http://$HaHost`:8123/" } else { $null }

  try {
    $a = Resolve-DnsName "homeassistant.local" -Type A -ErrorAction Stop |
      Select-Object -ExpandProperty IPAddress -First 1
    Write-Host ("  mDNS A   {0}" -f $a)
  } catch {
    Write-Host "  mDNS A   (none)"
  }
  try {
    $aaaa = @(Resolve-DnsName "homeassistant.local" -Type AAAA -ErrorAction Stop |
      Select-Object -ExpandProperty IPAddress)
    foreach ($ip in $aaaa) {
      if ($ip -like "fe80*") {
        Write-Host ("  mDNS AAAA {0}  << avoid .local; use {1}" -f $ip, ($(if ($uiUrl) { $uiUrl } else { "http://$HaHost/" })))
      } else {
        Write-Host ("  mDNS AAAA {0}" -f $ip)
      }
    }
  } catch { }

  Write-Host ""
  if ($coreOk -and $mqttOk) {
    Write-Host "VERDICT: Core UI + MQTT OK."
    Write-Host "  Browser: $uiUrl"
    if ($ui80 -and -not $ui8123) {
      Write-Host "  NOTE: ha core info port=80 — :8123 REFUSED is NORMAL, not Core down."
    }
  } elseif ($mqttOk -and -not $coreOk) {
    Write-Host "VERDICT: Mosquitto OK; Core UI neither :80 nor :8123."
    Write-Host "  VMware ha>: ha core info  (check port:) then ha core logs / rebuild"
  } elseif ($coreOk -and -not $mqttOk) {
    Write-Host "VERDICT: Core UI OK ($uiUrl); MQTT :1883 DOWN — start Mosquitto."
  } else {
    Write-Host "VERDICT: see table above."
  }
  Write-Host ""
  return ($coreOk -and $mqttOk)
}

do {
  $up = Invoke-ProbeOnce
  if (-not $up -and $AlsoTry -and -not $Watch) {
    foreach ($alt in $AlsoTry) {
      if ($alt -and $alt -ne $HaHost) {
        Write-Host "---- also try $alt (HA may have moved subnet) ----"
        $saved = $HaHost
        $HaHost = $alt
        $up = Invoke-ProbeOnce
        $HaHost = $saved
        if ($up) {
          Write-Host "TIP: panel Wi-Fi is 192.168.35.x — broker must be reachable from that subnet."
          Write-Host "     See docs/HA_MQTT_SUBNET_FIX.md (bridge HA to WLAN or use panel Ethernet)."
          break
        }
      }
    }
  }
  if (-not $Watch) { break }
  if ($up) {
    Write-Host "Core UI + MQTT UP — stop watching."
    break
  }
  Start-Sleep -Seconds $IntervalSec
} while ($true)
