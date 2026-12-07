# 本仓说明与 GitHub 发布记录

**仓库：** [portworld-solu/SM-43P-ESP32-S3-02](https://github.com/portworld-solu/SM-43P-ESP32-S3-02)  
**本地源：** `E:\show\lvglframe\customer_sdk_yc_s3_02`  
**组织：** [portworld-solu](https://github.com/portworld-solu)

实验室工作区里的通用 git 步骤见上级文档（若你在 monorepo 内开发）：`docs/GITHUB_COMMANDS.md`。本文只说明 **这一颗仓**。

---

## 1. 这个仓库是什么

面向 **YC-S3-02**（SM43P 系列第二代 480×480 中控）的开源 Hub SDK：

- ESP-IDF 5.5.x / ESP32-S3 / LVGL 8 / 十套 Hub 主题
- 相对第一代增加：**CH390 CS/INT 对调**、**UART0 RS485↔Zigbee（ZYZBP008）**、**光感 + 红外接近**

客户克隆地址：

```text
https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
```

---

## 2. 为什么不叫 YC-S3-02-ESP32-S3、也不并进第一代仓

| 仓库名 | 板 | 用途 |
|--------|----|------|
| [YC-SM43P-ESP32-S3](https://github.com/portworld-solu/YC-SM43P-ESP32-S3) | YC-SM43P | 第一代 Hub SDK |
| **SM-43P-ESP32-S3-02**（本仓） | **YC-S3-02** | 第二代：Zigbee / ALS / 以太网脚位不同 |

命名用 `SM-43P-…-02` 是为了在 GitHub 组织列表里紧挨第一代仓、一眼能区分「02 代板」，避免客户 clone 错仓库后按第一代引脚烧录。

**禁止：** 把本树 `git push` 到 `YC-SM43P-ESP32-S3`；也禁止把 `sdkconfig.board.yc_s3_02.defaults` 合回第一代。

---

## 3. 发布时实际执行的命令（可复核）

全部在 **产品目录** 执行，从未在 `E:\show\lvglframe` 根目录 `git add .`。

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02

# 空仓（不要 README 模板）
gh repo create portworld-solu/SM-43P-ESP32-S3-02 --public --description "YC-S3-02 (SM43P 2nd gen) ESP32-S3 Hub UI SDK: Zigbee, ALS/IR, CH390 CS/INT swap"

git init
git add -A
git status --short
git commit -m "Initial public snapshot of SM-43P-ESP32-S3-02 Hub SDK."
git branch -M main
git remote add origin https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
git push -u origin main
```

之后日常更新：

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git pull --ff-only origin main
git add -A
git status --short
git commit -m "Describe the customer-visible change."
git push origin main
```

`.gitignore` 已排除 `build/`、`managed_components/`、`sdkconfig`、`*.bin`。

---

## 4. 内容对照（给浏览 GitHub 的人）

| 想了解 | 打开 |
|--------|------|
| 产品定位 / 与第一代差异 | 仓库根 [README.md](../README.md) |
| 引脚与原理图 | [BOARD_PINOUT.md](./BOARD_PINOUT.md) |
| 相对旧板改了什么 | [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md) |
| 二次开发 API | [DEV_API.md](./DEV_API.md) |
| 文档地图 | [README.md](./README.md)（本 `docs/` 索引） |
| 分支（网关 / EFC） | [BRANCHES.md](./BRANCHES.md) |
| git 怎么切仓库和分支 | [GIT_WORKFLOWS.md](./GIT_WORKFLOWS.md) |

---

## 5. 产品分支（已从 `main` 拉出）

同一远程仓、三套固件树。**不要**把 `product/*` merge 回 `main`。

| 分支 | 本地改代码 | 提交 / push 入口 | 首条产品 commit |
|------|-----------|------------------|----------------|
| `main` | `customer_sdk_yc_s3_02\` | 本目录 | 分支说明 `170d9d6` |
| `product/zb-gw` | `customer_sdk_yc_s3_02_zb_gw\` | `_gh_s3_02_zb_gw\` | `3d7c393` |
| `product/efc` | `customer_sdk_yc_s3_02_efc\` | `_gh_s3_02_efc\` | `2b3fdca` |

创建时用 **git worktree**，没有改写 Hub 工作树：

```powershell
cd E:\show\lvglframe\customer_sdk_yc_s3_02
git worktree add E:\show\lvglframe\_gh_s3_02_efc product/efc
git worktree add -b product/zb-gw E:\show\lvglframe\_gh_s3_02_zb_gw main
# 在各 worktree 里 git rm 后 robocopy 产品源码，再 commit / push
```

日常同步命令见 [GIT_WORKFLOWS.md](./GIT_WORKFLOWS.md)。
