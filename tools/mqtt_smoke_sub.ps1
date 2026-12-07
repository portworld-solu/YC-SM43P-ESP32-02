<#
.SYNOPSIS
  Subscribe to HA Mosquitto without browser — proves panel MQTT path while :8123 is down.
.EXAMPLE
  .\mqtt_smoke_sub.ps1
#>
param(
  [string]$Broker = "192.168.35.46",
  [int]$Port = 1883,
  [string]$User = "yangchenggong",
  [string]$Password = "yangyunfang1234",
  [string]$Topic = "#"
)

$mosq = Get-Command mosquitto_sub -ErrorAction SilentlyContinue
if (-not $mosq) {
  Write-Host "mosquitto_sub not in PATH."
  Write-Host "Install Mosquitto clients, or use MQTT.fx:"
  Write-Host "  Host=$Broker Port=$Port User=$User Topic=homeassistant/# and sm43p-ha/#"
  Write-Host ""
  Write-Host "Meanwhile port check:"
  & "$PSScriptRoot\ha_lan_probe.ps1" -HaHost $Broker
  exit 1
}

Write-Host "Subscribing $Broker`:$Port topic=$Topic (Ctrl+C to stop)"
Write-Host "Expect homeassistant/+/+/sm43p-ha/config and sm43p-ha/... when panel is online."
& mosquitto_sub -h $Broker -p $Port -u $User -P $Password -t $Topic -v
