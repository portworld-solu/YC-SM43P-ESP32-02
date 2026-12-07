# Git 操作：一仓三分支（仓库 / 分支 / 本地目录）

适用于 [portworld-solu/SM-43P-ESP32-S3-02](https://github.com/portworld-solu/SM-43P-ESP32-S3-02)。  
分支含义见 [BRANCHES.md](./BRANCHES.md)。实验室总手册：工作区 `docs/GITHUB_COMMANDS.md`。

**永远不要在 `E:\show\lvglframe` 根目录 `git add` / `commit` / `push`。**

---

## 1. 本地目录怎么对应

实验室里 **三份源码目录 + 一个真正的 git 仓**：

| 你改代码的地方 | GitHub 分支 | 谁负责 push |
|----------------|-------------|-------------|
| `customer_sdk_yc_s3_02\` | `main` | **本目录就是 git 仓**（origin 已绑） |
| `customer_sdk_yc_s3_02_zb_gw\` | `product/zb-gw` | worktree **`_gh_s3_02_zb_gw`**（已建） |
| `customer_sdk_yc_s3_02_efc\` | `product/efc` | worktree **`_gh_s3_02_efc`**（已建） |

worktree 已存在时不要再 `git worktree add`。复核：

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git worktree list
```

之后：在 `customer_sdk_yc_s3_02_*` 里开发，用 robocopy 拷到对应 `_gh_s3_02_*`，在 worktree 里 commit / push。  
**不要**在 `customer_sdk_yc_s3_02` 里长期 `checkout product/efc`，否则 Hub SDK 文件会被换成演示工程。

同步命令（禁止 `/MIR` 除非同时 `/XD .git`）：

```powershell
function Sync-Tree($src, $dst) {
    if (-not (Test-Path "$dst\.git")) { throw "not a git dir: $dst" }
    robocopy $src $dst /E /XD .git build managed_components .vscode .idea /XF sdkconfig sdkconfig.old dependencies.lock
    if ($LASTEXITCODE -ge 8) { throw "robocopy $LASTEXITCODE" }
    $global:LASTEXITCODE = 0
}
```

---

## 2. 更新 `main`（Hub SDK）

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git checkout main
git pull --ff-only origin main
# 编辑文件
git add -A
git status --short
git commit -m "Describe the Hub SDK change."
git push origin main
```

---

## 3. 更新 `product/zb-gw`（网关）

在工作树改 `customer_sdk_yc_s3_02_zb_gw`，然后：

```powershell
# 若已建 worktree：
Sync-Tree E:\show\lvglframe\customer_sdk_yc_s3_02_zb_gw E:\show\lvglframe\_gh_s3_02_zb_gw
cd E:\show\lvglframe\_gh_s3_02_zb_gw
git add -A
git status --short
git commit -m "Describe the Zigbee gateway change."
git push origin product/zb-gw
```

没有 worktree、只用一份 git 目录时（会暂时换掉 SDK 文件，做完必须切回 `main`）：

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git checkout product/zb-gw
Sync-Tree E:\show\lvglframe\customer_sdk_yc_s3_02_zb_gw (Get-Location)
git add -A
git commit -m "Describe the Zigbee gateway change."
git push origin product/zb-gw
git checkout main
```

---

## 4. 更新 `product/efc`（EFC / GIF）

```powershell
Sync-Tree E:\show\lvglframe\customer_sdk_yc_s3_02_efc E:\show\lvglframe\_gh_s3_02_efc
cd E:\show\lvglframe\_gh_s3_02_efc
git add -A
git commit -m "Describe the EFC demo change."
git push origin product/efc
```

---

## 5. 从 `main` 新建产品分支（`product/efc` / `product/zb-gw` 已做过）

**不要**在 `customer_sdk_yc_s3_02` 里 `git rm` 再覆盖，那会暂时毁掉 Hub 工作树。正确做法是 **worktree**：

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git checkout main
git pull --ff-only origin main

git worktree add -b product/new-name E:\show\lvglframe\_gh_s3_02_new main
git -C E:\show\lvglframe\_gh_s3_02_new rm -r -f --quiet .
robocopy E:\show\lvglframe\<产品源码目录> E:\show\lvglframe\_gh_s3_02_new /E /XD .git build managed_components .vscode .idea /XF sdkconfig sdkconfig.old dependencies.lock
git -C E:\show\lvglframe\_gh_s3_02_new add -A
git -C E:\show\lvglframe\_gh_s3_02_new commit -m "Add product/new-name: describe the tree."
git -C E:\show\lvglframe\_gh_s3_02_new push -u origin product/new-name
```

`customer_sdk_yc_s3_02` 始终停在 `main`。`git rm` 只在 worktree 里做，不会删 `.git`。

---

## 6. 客户：按分支取代码

```powershell
git clone https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
cd SM-43P-ESP32-S3-02
git branch -a
git checkout product/zb-gw
```

或一条命令只拉一个分支（见 [BRANCHES.md](./BRANCHES.md) §4）。

看远程有哪些分支：

```powershell
git ls-remote --heads https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
```

---

## 7. 板级修复如何打到三个分支

1. 先在 `main` 改并 push。  
2. 记下 commit：`git log -1 --oneline`。  
3. 产品目录 **手工摘必要文件**（`board_bsp` / 引脚 defaults），或：

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git fetch origin
git checkout product/zb-gw
git cherry-pick <main上的sha>
# 冲突时停下来，不要 merge 整棵 main
git push origin product/zb-gw
git checkout main
```

LVGL 8/9 冲突大时不要 cherry-pick UI，只同步 BSP。

---

## 8. 故障

| 现象 | 处理 |
|------|------|
| `customer_sdk_yc_s3_02` 里突然变成 EFC/网关文件 | `git checkout main` |
| `Your local changes would be overwritten` | 先 commit 或 stash，再切分支 |
| push 超时 | 再执行一次 `git push origin <分支名>` |
| 三个目录都执行了 `git init` | 产品目录不应单独成仓；以 `customer_sdk_yc_s3_02\.git` 为准 |
| 想把网关合进 main | **不要 merge**；只同步共用 BSP |
