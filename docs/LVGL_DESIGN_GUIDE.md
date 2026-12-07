# LVGL 设计方式与仿照指南

本文把本工程（YC-S3-02 Hub SDK）里 **LVGL 从硬件到页面** 的完整设计方法拆开说明，供其它程序按同一套架构仿照落地。  
不是「怎么用 LVGL API」，而是「本仓库为什么这样分层、怎么启动、怎么刷新、怎么接业务」。

**当前默认主题 Slate：** 第 8 / **8A** 节按「每个页面的对象树、布局算法、事件与共享/主题分界」做深度拆解；换皮或新开工程优先读 8A。

相关文档：

| 文档 | 用途 |
|------|------|
| [ARCHITECTURE_EN.md](./ARCHITECTURE_EN.md) | 整机分层总图 |
| [THEME_SECONDARY_DEV.md](./THEME_SECONDARY_DEV.md) | 换皮 / 二次开发入口 |
| [api_guide/zh/14_gui_task.md](./api_guide/zh/14_gui_task.md) | 跨线程投递 UI |
| [api_guide/zh/guides/G01_modbus_rs485_lvgl.md](./api_guide/zh/guides/G01_modbus_rs485_lvgl.md) | 屏控总线实战 |
| [api_guide/zh/guides/G07_theme_parity_checklist.md](./api_guide/zh/guides/G07_theme_parity_checklist.md) | 多主题对齐清单 |
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 屏 / 触摸 / 扩展器引脚 |

---

## 0. 一句话心智模型

```text
硬件 BSP 只负责「把屏和触摸挂上 LVGL」；
hub_ui 只负责「路由 + 重建 + 壳层 + 线程安全刷新」；
ui/themes/<id> 只负责「这一套皮肤的页面构图」；
hub_model 是唯一业务真相；
任何非 LVGL 任务改屏，必须经 gui_task → lvgl_port_lock → lv_async_call。
```

仿照时请保持这五层边界，不要把总线读写、I2C 传感器轮询塞进 LVGL 回调。

---

## 1. 分层架构（仿照时先画这张图）

```text
┌─────────────────────────────────────────────────────────────────┐
│  A. 主题包 Product UI                                            │
│     ui/themes/<id>/{boot,home,pages_*,palette,theme_local}.c     │
│     职责：构图、配色、本主题 chrome；禁止总线 I/O                  │
└──────────────────────────────▲──────────────────────────────────┘
                               │ hub_theme_build(parent, route)
┌──────────────────────────────┴──────────────────────────────────┐
│  B. Hub 壳层 Runtime                                             │
│     main/hub_ui/core|pages|features                              │
│     职责：路由、历史栈、shell、手势导航、字体、图标缓存、toast    │
└──────────────────────────────▲──────────────────────────────────┘
                               │ hub_model_* / hub_ui_refresh
┌──────────────────────────────┴──────────────────────────────────┐
│  C. 业务模型 + 外设桥                                            │
│     hub_core(hub_model) · main/app(RS485/Modbus/bus_bridge)      │
│     main/gui(ui_bg_task / gui_task / lvgl_rt_tuning)             │
└──────────────────────────────▲──────────────────────────────────┘
                               │ lvgl_port_* / board_* API
┌──────────────────────────────┴──────────────────────────────────┐
│  D. 板级显示栈 BSP                                               │
│     board_bsp: ST7701 RGB + GT911 + 背光 + flush/cache           │
│     esp_lvgl_port: taskLVGL + tick + disp/touch 注册             │
└──────────────────────────────▲──────────────────────────────────┘
                               │
                    ESP-IDF · LVGL 8.x · managed_components
```

| 层 | 改什么 | 不改什么 |
|----|--------|----------|
| A 主题 | 首页布局、色板、卡片外观 | 路由枚举、总线协议、锁 |
| B hub_ui | 导航规则、共享页、图标枚举 | RGB 时序、GPIO |
| C 应用 | 点表、桥接、后台采样 | LVGL flush 细节 |
| D BSP | 换屏/换触摸/换引脚 | 主题页面树 |

---

## 2. 技术选型（本工程固定值）

| 项 | 本工程选择 | 仿照建议 |
|----|------------|----------|
| LVGL 版本 | **8.4.x**（`lvgl__lvgl`） | 不要混用 LVGL9-only Kconfig |
| 端口 | Espressif `esp_lvgl_port` | 统一用 `lvgl_port_lock/unlock` |
| 分辨率 | 480×480 | 全屏对象一律按 `H_RES×V_RES` |
| 像素格式 | RGB565 → 面板 COLMOD RGB18 | FB 按 RGB565 填/刷 |
| 刷屏模式 | **direct_mode + 双 FB + bounce + avoid_tear** | PSRAM FB 必须 cache sync |
| 触摸 | GT911 @ I2C1 | 与传感器同总线时加排他锁 |
| 资源 | SPIFFS `/spiffs`，LV 盘符 `S:` | PNG mask 预解码到 PSRAM |
| 主题切换 | **编译期** `APP_UI_THEME_ID` | 一次只链一套主题源文件 |

Kconfig 入口：`config/sdkconfig.lvgl.defaults`（刷新周期、FS、PNG、字体等）。

---

## 3. 启动时序（必须按序，仿照时照抄顺序）

`main/main.c` 的显示相关顺序是刻意设计的：

```text
1. NVS / Wi-Fi foundation / low_power
2. app_spiffs_mount()                    ← PNG 路径可用
3. lvgl_rt_fill_port_cfg(&cfg)
4. board_display_start_with_lvgl_cfg()   ← I2C + 扩展器 + ST7701 + LVGL disp/touch
5. lvgl_rt_start_hw_tick_1ms()           ← 可选 GPTimer 1ms tick
6. ETH / 背光 init(0%) / RTC / UART mux / ALS / RS485
7. lvgl_port_lock
      · 暂停 refr timer
      · 放宽 TWDT（首帧 PNG 可能很长）
      · app_ui_start() → hub_ui_init()
      · 打开 invalidation
      · lv_async_call(首帧 refr + 开背光)
8. lvgl_port_unlock
9. gui_task_init() / ui_bg_task_init() / bus_bridge / Wi-Fi …
```

### 3.1 为什么要「先黑屏、后首帧、再开背光」

1. RGB FB 在 PSRAM 默认常为 `0xFF`（白）；BSP 先清黑。  
2. `board_display_start_*` 注册 disp 后立刻 **关 invalidation + pause refr**，避免 `taskLVGL` 在 `ui_init` 前刷白屏。  
3. `hub_ui_init` 建完整棵树（含 SPIFFS PNG）可能阻塞数秒；期间 TWDT 对 CPU1 idle 放宽。  
4. 首帧 `lv_refr_now` 完成后再 `board_backlight_on()`，避免用户看到半成品闪屏。

仿照检查清单：

- [ ] 背光默认 0%，首帧后再开  
- [ ] UI 构建期间 refr 暂停  
- [ ] 持 `lvgl_port_lock` 做 `app_ui_start`  
- [ ] 长 PNG 路径考虑 WDT / 栈位置（LVGL 栈必须 INTERNAL，见 §5）

---

## 4. BSP：屏 + 触摸怎么挂到 LVGL

入口：`components/board_bsp`  
头文件：`withthewind_board_lvgl_init.h`  
实现：`withthewind_board_lvgl_init.c`

### 4.1 职责拆分

| 步骤 | 函数/模块 | 做什么 |
|------|-----------|--------|
| I2C | `board_i2c_init` | TP_SCL/SDA；可与 NCA9555 共享 |
| LCD | `board_lcd_init` | 扩展器复位 → 3-wire SPI 初始化 ST7701 → RGB panel |
| LVGL port | `lvgl_port_init` | 创建 `taskLVGL` |
| 注册显示 | `lvgl_port_add_disp_rgb` | direct_mode / avoid_tear / bounce |
| flush 包装 | `board_lvgl_flush_sync_cb` | 全帧 flush 前对 PSRAM FB `esp_cache_msync` |
| 触摸 | `lvgl_port_add_touch` + `board_tp_indev_read` | GT911；读前抢 TP I2C 锁 |
| 背光 | `board_backlight_*` | LEDC 或扩展器软 PWM |

### 4.2 关键设计点（换屏时对照）

1. **时序表来自面板厂商 txt**（porch / pclk），不要用「差不多」的通用时序硬顶。  
2. **Sleep Out(`0x11`) 必须先发**；本工程注释明确：厂商表若把 `0x11` 放最后会导致白屏。  
3. **MADCTL 与 `rgb_ele_order` 不要双重翻转**（双 swap → 色乱）。  
4. **avoid_tear 开启时**：LVGL draw buffer = 整屏像素，绑到 panel FB（`direct_mode`），局部 `BUF_HEIGHT` 条带模式不够画满 480×480。  
5. **bounce_buffer 高度**必须整除 `v_res`（IDF 要求 `frame_bytes % bounce_bytes == 0`）。  
6. **触摸镜像/交换**走 Kconfig（`CONFIG_BOARD_TOUCH_MIRROR_*`），不写死在业务层。

### 4.3 仿照另一块屏的最小改动面

```text
改：分辨率宏、RGB GPIO、timings、init_cmds、触摸驱动与坐标变换
不改：hub_ui 路由、gui_task、主题 rebuild 策略
```

对外只暴露：

```c
esp_err_t board_display_start_with_lvgl_cfg(const lvgl_port_cfg_t *lvgl_cfg);
void board_display_present_fb(const void *rendered_fb); /* 少数手动 present 场景 */
esp_err_t board_backlight_set(int percent);
```

业务代码不要直接碰 `esp_lcd_panel_*`。

---

## 5. LVGL 实时调优（任务、tick、核亲和）

文件：`main/gui/lvgl_rt_tuning.c`

| 配置项 | 设计意图 |
|--------|----------|
| `taskLVGL` 绑核（默认 Core1） | 刷新/动画独占一核 |
| `gui_task` 绑**另一核** | 投递 UI 不抢占 refresh |
| 优先级：`taskLVGL` > `gui_task` > `ui_bg` | 跟手优先于后台 I/O |
| `timer_period_ms = 1` | 与 1ms tick 对齐 |
| `task_max_sleep_ms ≤ 20` | 触摸后尽快跑 `lv_timer_handler` |
| `task_stack_caps = INTERNAL` | SPIFFS/PNG 会关 cache；PSRAM 栈会 assert |
| 可选 GPTimer 1ms → `lv_tick_inc(1)` | tick 不依赖 FreeRTOS tick 抖动 |

仿照原则：**UI 刷新任务与「帮 UI 干活的投递任务」分核、分优先级**。

---

## 6. 线程模型与跨线程改 UI（硬规则）

### 6.1 谁可以碰 LVGL API？

| 上下文 | 允许 | 禁止 |
|--------|------|------|
| `taskLVGL` / 已持 `lvgl_port_lock` | `lv_*` 全部 | 阻塞 UART/Modbus/I2C 长事务 |
| `gui_task` | 抢锁后 `lv_async_call` | 自己直接 `lv_label_set_text` 且不锁 |
| Wi-Fi / MQTT / Modbus / ALS 任务 | 改 `hub_model` + `gui_task_post_lvgl` | 直接改 `lv_obj_t` |
| LVGL 事件回调 | 改 model、入队、`hub_ui_refresh` | `while` 等总线应答 |

### 6.2 `gui_task` 投递路径

```text
业务任务
  → gui_task_post_lvgl(cb, heap_msg)     // 队列，满则 fail_free
  或 gui_task_notify_lvgl(cb, NULL)      // 轻量覆盖通知（如温湿度）
      → gui_task 抢 lvgl_port_lock
          → lv_async_call(cb, user_data)
          → lvgl_rt_notify_lvgl_task()   // 叫醒 taskLVGL
              → cb 在 LVGL 上下文执行
```

标准模式见 `docs/api_guide/zh/14_gui_task.md`。

### 6.3 后台采样：`ui_bg_task`

- 轮询 AHT20 等慢设备。  
- 与 GT911 共享 I2C：走 `board_tp_i2c_lock`；exclusive 期间跳过。  
- 结果写入 pending → `gui_task_notify_lvgl` → 应用到 `hub_model` / 刷新。

**仿照红线：传感器读数永远不在 LVGL 回调里做。**

---

## 7. Hub UI 运行时设计

### 7.1 目录

```text
main/hub_ui/
├── core/
│   ├── hub_ui.c / .h      # 路由、rebuild、refresh、init
│   ├── hub_shell.c        # 顶栏 + 可滚 body + 底点
│   ├── hub_nav.c          # 左右滑主页 pager
│   ├── hub_theme.h        # palette / card API
│   ├── hub_font.*         # 正文字体统一入口
│   ├── hub_icons.*        # SPIFFS PNG 缓存
│   └── hub_i18n.*         # 中英字符串
├── pages/                 # 多主题共享页（房间/设置/…）
├── features/              # 传感校准等功能块
└── stubs/                 # 兼容 SquareLine/旧符号的薄头文件
```

### 7.2 路由 = 页面 ID

`hub_route_t`（`hub_ui.h`）是整机导航契约。主题包用 `switch(route)` 实现 `hub_theme_build`，壳层不关心页面长什么样。

主 pager（可横滑）：`HOME → ROOM → SCENES → ENERGY`。  
设置类走历史栈：`hub_ui_go` push，`hub_ui_back` pop。

### 7.3 刷新策略：整页重建（Rebuild）

本工程**不以「改几个 label」为默认更新方式**，而是：

```text
hub_ui_refresh / hub_ui_go
  →（可选）记录 scroll_y
  → hide root
  → discard 编辑 overlay
  → disable invalidation
  → lv_obj_clean(root)
  → hub_theme_build(root, route)   // 主题一次性画完
  → toast / 恢复 scroll
  → enable invalidation + lv_refr_now
```

优点：状态永远跟 `hub_model` 一致，无脏控件。  
代价：频繁刷新要克制；编辑页用 `hub_ui_notify_soft()` 只弹 toast，避免撕树。

仿照时二选一即可，但**不要混用**：要么全量 rebuild，要么细粒度 diff；本仓库选前者。

### 7.4 Shell 约定

`hub_shell_create(parent, title, show_back)`：

- 固定 480×480 列布局：header / scroll body / dots。  
- `lv_obj_set_user_data(shell, body)`，`user_data(body)=dots`，rebuild 后可用同一约定找 body 恢复滚动。  
- 控件加 `LV_OBJ_FLAG_GESTURE_BUBBLE`，手势才能冒泡到根上的 swipe。

### 7.5 手势导航

`hub_nav_attach(root)`：

- 仅主 pager 左右切页；设置页不参与。  
- 滑条 / 开关 / 输入等控件上 `hub_nav_obj_blocks_swipe` 拦截，防误切页。  
- Room 多子页先切 `room_subpage`，到边界再切路由。  
- 有冷却时间，防连滑。

---

## 8. 主题包设计（换皮 / 新程序仿照）

当前默认主题：`APP_UI_THEME_SLATE`（`main/app_ui_theme_select.h`）。  
下文以 **Slate** 为金标准做逐处拆解；其它主题只换「首页 IA + 色板 + chrome」，共享页逻辑不变。

### 8.1 所有权：主题写什么、共享层写什么

```text
ui/themes/slate/                    main/hub_ui/
┌─────────────────────────┐         ┌──────────────────────────────┐
│ palette.c               │ 色板    │ hub_ui.c     路由/rebuild     │
│ theme_local.c           │ 事件+chrome │ hub_shell.c  顶栏/body/dots │
│ home.c                  │ ★ 首页IA│ hub_nav.c    左右滑 pager     │
│ pages_room.c            │ 薄包装 →│ hub_room_ui.c AdaptiveGrid    │
│ pages_scenes.c          │ 薄包装 →│ hub_pages_common.c 情景/能耗… │
│ pages_ops.c             │ 薄包装 →│ hub_pages_life.c 设置/日程…   │
│ pages_life.c            │ 薄包装 →│ hub_icons / hub_font / i18n   │
│ boot.c                  │ 路由表  │                              │
└─────────────────────────┘         └──────────────────────────────┘
```

| 层级 | 路径 | 改主题时要不要动 |
|------|------|------------------|
| **主题专属构图** | `ui/themes/<id>/home.c` | **是** — 每套主题首页信息架构不同 |
| **主题外观** | `palette.c` + `theme_card_chrome()` | **是** |
| **主题事件助手** | `theme_local.c`（`go_cb` / `room_cb` / `lbl` / `quickbar`） | 多数可抄；首页若用不同控件再改 |
| **共享业务页** | `main/hub_ui/pages/*` | **否** — 改一次全主题受益 |
| **壳 / 导航** | `hub_shell` / `hub_nav` | **否** |

原则：**业务控件密度与交互放共享层；主题只负责「第一眼长什么样」和卡片外轮廓。**

### 8.2 一套主题的文件契约

| 文件 | 必须提供 | Slate 实际角色 |
|------|----------|----------------|
| `palette.c` | `hub_palette()` | 冷灰底 + 青绿 accent，`radius=12` |
| `theme_local.h/.c` | 事件回调、`theme_card_chrome`、`lbl`/`btn_go`/`quickbar`、各 `build_*` 声明 | 首页专属 helper + 全主题同名回调 |
| `boot.c` | `hub_theme_build` + `app_ui_start` | `switch(route)` 分发 |
| `home.c` | `build_home` | **唯一重度主题页** |
| `pages_room.c` | `build_room` | 一行：`hub_build_room_page(parent)` |
| `pages_scenes.c` | `build_scenes` | → `hub_build_scenes` |
| `pages_ops.c` | energy/gateway/network/points | → `hub_build_*` |
| `pages_life.c` | settings/security/schedule/hvac | → `hub_build_*` |

主题之间**禁止互相 `#include`**；只依赖 `main/hub_ui/` 与 `hub_model.h`。

### 8.3 编译期选型

```c
/* main/app_ui_theme_select.h — 只改这一行 */
#define APP_UI_THEME_ID APP_UI_THEME_SLATE
```

`main/CMakeLists.txt` 通过 `resolve_ui_theme.cmake` 把**唯一**主题目录源文件编进固件。

### 8.4 `boot.c`：路由表 = 主题对外契约

```c
void hub_theme_build(lv_obj_t *parent, hub_route_t route)
{
    switch (route) {
    case HUB_ROUTE_HOME:       build_home(parent); break;           /* 主题自己画 */
    case HUB_ROUTE_ROOM:       hub_build_room_page(parent); break;  /* 共享 */
    case HUB_ROUTE_ROOM_EDIT:  hub_build_room_edit(parent); break;
    case HUB_ROUTE_ROOM_MB_EDIT: hub_build_room_mb_edit(parent); break;
    case HUB_ROUTE_APPLIANCES: hub_build_appliances(parent); break;
    case HUB_ROUTE_SCENES:     hub_build_scenes(parent); break;
    case HUB_ROUTE_ENERGY:     hub_build_energy(parent); break;
    case HUB_ROUTE_GATEWAY:    hub_build_gateway(parent); break;
    case HUB_ROUTE_SETTINGS:   hub_build_settings(parent); break;
    case HUB_ROUTE_NETWORK:    hub_build_network(parent); break;
    case HUB_ROUTE_SECURITY:   hub_build_security(parent); break;
    case HUB_ROUTE_SCHEDULE:   hub_build_schedule(parent); break;
    case HUB_ROUTE_SENSOR_CAL: hub_build_sensor_cal(parent); break;
    case HUB_ROUTE_HVAC:       hub_build_hvac(parent); break;
    case HUB_ROUTE_POINTS:     hub_build_points(parent); break;
    case HUB_ROUTE_STANDBY:    hub_build_standby(parent); break;
    default: build_home(parent); break;
    }
}

void app_ui_start(void) { hub_ui_init(); }
```

`hub_ui_init` → `rebuild_route` → `hub_theme_build(s_root, s_route)`。  
主题包**不持有** root；root 由壳层创建，主题只往 `parent` 上挂子树。

---

## 8A. 当前主题（Slate）逐处 LVGL 结构设计

### 8A.1 通用构图习惯（所有页面共用）

每个 builder 都遵循同一套 LVGL 习惯：

```c
lv_obj_t *obj = lv_xxx_create(parent);
lv_obj_remove_style_all(obj);          /* 去掉默认 theme 边距/边框 */
/* 再用 hub_apply_* / 手动 set_style_* 上色 */
lv_obj_set_flex_flow / LV_LAYOUT_GRID; /* 布局优先 flex/grid，少用绝对坐标 */
```

| 习惯 | 原因 |
|------|------|
| 先 `remove_style_all` | LVGL 默认 theme 会干扰 Hub 色板 |
| 尺寸多用 `LV_PCT(100)` / `flex_grow` | 适配 480 固定画布仍可伸缩分区 |
| 颜色只取 `hub_palette()` 槽位 | 换主题不改共享页代码 |
| 文案 `hub_tr("中","EN")` | 跟 `hub_model()->settings.lang_zh` |
| 图标 `hub_ico_add(parent, HUB_ICO_*, color, size)` | SPIFFS mask，禁止用 `LV_SYMBOL_*` 冒充产品图标 |
| 事件 `user_data` 传 route / room idx / 字符串字面量 | rebuild 后指针仍有效（静态数据） |
| 动态参数用 `ud_alloc` 池（房间页） | 避免每次 `malloc`；rebuild 时池下标归零 |

**不要在 `build_*` 里：** 读 AHT20 / 发 Modbus；缓存跨页 `lv_obj_t *`；创建指望 rebuild 后仍存活的裸 timer（时钟例外：挂在对象上并在 `DELETE` 时清）。

---

### 8A.2 色板语义（`palette.c`）

`hub_palette_t` 是**设计 token**，不是「随便几个颜色」：

| 槽位 | 用途 | Slate 典型值 |
|------|------|--------------|
| `bg_deep` → `bg_base` | 屏背景竖向渐变 | 15,18,20 → 22,26,30 |
| `bg_card` / `bg_card2` / `bg_elev` | 卡片 / pill / 抬升态 | 逐级变亮 |
| `line` | 分割线、未激活左边条 | 40,44,48 |
| `t1`…`t4` | 主文案 → 弱文案四级 | 白 → 灰 |
| `accent` / `accent2` | 品牌强调、激活边 | 青绿 |
| `on` / `warm` / `heat` / `cool` / `violet` / `alert` | 状态语义色 | 绿/黄/橙/青/紫/红 |
| `ink_on` | accent 底上的反色字 | 深绿 |
| `radius` / `radius_sm` | 圆角 token | 12 / 8 |
| `name` | 字符串 id（`"slate"`） | 共享页用它做特例分支 |

共享页里偶发 `strcmp(p->name, "zen")` 等，是为了极少数几何差异（直角/无阴影），**新主题应尽量靠 chrome + palette 消化差异，少加 name 分支。**

---

### 8A.3 卡片两层样式

```text
hub_apply_card(obj, active)     ← 共享：底色/圆角/描边/padding（认 palette）
    +
theme_card_chrome(obj, active)  ← 主题：左边条 / 阴影 / 直角 / bevel…
=
hub_apply_card_themed(...)      ← 一键调用
```

**Slate chrome：** 激活时左侧 3px accent 边条（仪表盘选中感）。  
对比其它主题（同一 API，不同视觉）：

| 主题 | `theme_card_chrome` 特征 |
|------|-------------------------|
| slate | active 左边条 |
| zen | radius 0、发丝边、无阴影 |
| sand | 大圆角 + 轻阴影 |
| bloom | radius 28 + 玫瑰色阴影 |
| pulse | `hub_hud_bevel` HUD 斜切 |
| metro | 直角；active 整卡填 accent |
| ocean | active 用 outline |
| dusk | 半透明 + violet 边 |

仿照新皮肤：先改 palette，再改 chrome；共享页无需重写。

---

### 8A.4 首页 `build_home` — 主题专属 IA（Slate）

Slate 首页**不用** `hub_shell`（无返回键、无底点），自己铺满 480×480：

```text
s_root (hub_ui)
└── root 480×480  COLUMN pad=14 row=10     ← build_home
    ├── head  h=40  ROW space-between
    │     ├── clock (hub_clock_label + timer)
    │     ├── "Slate Hub"
    │     └── Wi-Fi btn → HUB_ROUTE_NETWORK
    ├── pills  h=28  ROW                  ← protos[0..2] 状态胶囊
    │     └── ×3 pill → HUB_ROUTE_GATEWAY
    ├── clim   h=112 全宽卡片             ← 温湿度 → SENSOR_CAL
    │     ├── 说明 label (t3)
    │     ├── 温度 (clock 字号, accent)
    │     └── 湿度 (clock 字号)
    ├── grid   flex_grow  GRID 2×2        ← 四房间入口
    │     └── ×4 room card → room_cb(i)
    └── quickbar h=58  ROW ×4             ← 情景/安防/日程/设置
```

**设计意图：**

1. **顶栏** — 时间（本地 timer 更新）+ 品牌名 + Wi‑Fi 捷径；Wi‑Fi 图标随 `m->protos[3].ok` 切换。  
2. **协议 pills** — 只展示非 Wi‑Fi 的 3 路协议健康色（`on`/`alert`），点击进总线总览。  
3. **气候英雄卡** — 读 `hub_climate_*`（已含校准偏移），无模块显示 `--`；整卡可点进校准页。  
4. **房间 2×2** — `hub_apply_card` + 左边条；图标 `hub_ico_for_room(i)`；副文案 `N pts · Active/Idle`。  
5. **quickbar** — 主题本地四宫快捷，不进主 pager 历史栈语义（仍是 `hub_ui_go`）。

数据全部来自 `hub_model()` / `hub_climate_*`；**构图完成后不再保留控件指针**，刷新=整页重建。

其它主题对比（仍只改 home）：

| 主题 | 首页差异要点 |
|------|--------------|
| sand | 大字时钟英雄区 + 纸感竖向渐变，房间列表式 |
| zen | 极简大时钟，少卡片 |
| ink | 更偏矩阵/设备区 |

---

### 8A.5 Shell 页通用骨架（情景 / 能耗 / 设置…）

除 HOME / 部分 STANDBY 外，共享页统一：

```text
parent (s_root 子树)
└── shell 480×480 COLUMN          ← hub_shell_create(parent, title, show_back)
    ├── head  h≈60  ROW
    │     ├── back btn 或 clock
    │     ├── title
    │     └── theme name (弱)
    ├── body  flex_grow SCROLL_VER  ← hub_shell_body(shell)
    │     └── … 页面内容 …
    └── dots  h=24                  ← hub_shell_set_dots(shell, count, active)
```

约定：

- `user_data(shell) = body`，`user_data(body) = dots` → rebuild 后可找回滚动位置。  
- 子控件加 `LV_OBJ_FLAG_GESTURE_BUBBLE`，左右滑才能冒泡到 `hub_nav`。  
- 主 pager 四页 dots 索引：Home=0 Room=1 Scenes=2 Energy=3（Room 多子页时 dots 改为子页数）。

---

### 8A.6 房间页 AdaptiveGrid（共享 · 最复杂）

入口：`pages_room.c` → `hub_build_room_page`（`hub_room_ui.c`）。

#### 对象树

```text
shell
├── head（房间名 或 "客厅  1/2"）
├── body
│   ├── tabs ROW：4 房间切换 +「编辑」
│   └── grid（AdaptiveGrid）
│         └── cell × N → paint_widget(...)
└── dots（主 pager 或子页指示）
    + 多页时 shell 上浮动 ◀ ▶
```

#### 槽位算法（对齐 Smart-LVGL `lv_nt_slot`）

本页最多展示 **6** 个启用控件（`PAGE_SIZE`）；更多则 `room_subpage` 分页，手势先翻子页再切路由。

| 本页控件数 n | 布局 | tile 类型 |
|--------------|------|-----------|
| 1 | 1×1 全屏 | `SINGLE` |
| 2 / 3 | 单列 2/3 行 | `TALL` |
| 4 | 2×2 | `HALF` |
| 5 | 顶行通栏 + 下 2×2 | 首 `WIDE`，余 `HALF` |
| 6 | 2×3 | `HALF` |

`n==5` 时把 `CLIM`/`THERMO` 排到通栏位（更适合大温度数字）。

每种 tile 有固定 **metrics 表**（pad / badge / 电源钮 / 滑条高度 / 是否用 spacer / 是否大号温度字），保证 480 屏上不挤爆。

#### `paint_widget`：按控件类型分支（同一 cell 内 COLUMN）

| `hub_wtype_t` | LVGL 结构 | 交互 |
|---------------|-----------|------|
| ONOFF / FAN / PLUG | `[badge\|pwr]` → title+ON/OFF | 点 cell / 电源 → `toggle` + `bus_notify` |
| DIMMER | `[badge\|pwr]` → name+% → `lv_slider` | 滑条 `VALUE_CHANGED`/`RELEASED`；关时 opa 40% |
| CURTAIN / SHUTTER | `[badge\|name\|%]` → 三键 100/50/0 | 窗帘左右停 / 卷帘上下停 |
| CLIM / THERMO | `[badge\|title\|pwr]` → 温度 +/− | HALF 格不用 clock 大字防溢出 |

回调固定顺序：

```text
改 hub_model_* → hub_ui_refresh() → app_beep_* → app_bus_bridge_notify_widget()
```

滑条清掉 `GESTURE_BUBBLE`，避免拖动时触发翻页。

#### 编辑相关路由（仍属共享房间体系）

| 路由 | 结构要点 |
|------|----------|
| `ROOM_EDIT` | shell + 槽位列表；类型选择用 **scrim overlay**（不全页撕树） |
| `ROOM_MB_EDIT` | Modbus 绑定编辑；可作 overlay |
| `APPLIANCES` | 设备清单页 |
| `SECURITY` | 布防/区域 |

编辑中总线 toast 走 `hub_ui_notify_soft()`，避免 `refresh` 打断正在点的 overlay。

---

### 8A.7 情景 / 能耗 / 网关 / 网络 / 点表（`hub_pages_common.c`）

| 页 | LVGL 结构要点 |
|----|----------------|
| **Scenes** | shell + 当前情景文案 + **2×3 GRID**；每格 badge 色块 + 标题/副标题；`scene_cb` → `hub_model_apply_scene` + refresh |
| **Energy** | shell + hero 今日 kWh 卡 + 分类进度条；可挂 `hub_energy_ring` |
| **Gateway** | 协议行：`hub_ico_for_proto` + 健康；Wi‑Fi 行跳 `NETWORK` |
| **Network** | 配网/SSID 相关（接 cloud_wifi 状态进 model） |
| **Points** | 点表只读/概览 |
| **Standby** | 低功耗待机：大时钟 + 2×2 情景捷径（无完整 shell 导航） |

情景格激活时用 `lv_color_mix(hue, bg_card, …)` 做淡染色，而不是换一套控件树。

---

### 8A.8 设置 / 日程 / 暖通 / 传感校准（`hub_pages_life.c`）

#### Settings 信息架构（纵向滚动列表）

```text
body
├── 节标题「显示」
│     ├── 亮度块 hub_build_brightness_block
│     ├── 夜间模式 row + switch
│     └── 低功耗待机 row + switch
│           └──（开启后）dropdown 超时 + 预览按钮
├── 节标题「系统」
│     ├── 语言 row（整行点击 toggle）
│     ├── 传感校准 → SENSOR_CAL
│     ├── 网络 → NETWORK
│     ├── 日程 → SCHEDULE
│     ├── 房间控件 → ROOM_EDIT
│     ├── 总线与点表 → GATEWAY
│     └── 触控音 switch
└── 页脚 "Hub UI Kit · slate · V1.0"
```

行组件模式：

- `mk_setting_row`：左图标 + 标题/副标题，右挂 switch。  
- `mk_nav_row`：整行 `go_cb` 跳路由。  
- dropdown 用 `hub_style_dropdown`（列表用 CJK 字体，▼ 仍 Montserrat）。

#### Schedule

列表 + **底部/浮层编辑 sheet**（滚轮选时、星期 mask）；打开 sheet 时尽量不销毁整页（局部 overlay），保存后 `hub_ui_refresh`。

#### HVAC

空调/地暖设定：步进按钮 + 开关；同样 model → refresh。

#### Sensor cal

`hub_shell` + `hub_build_climate_offset_block`（features）：温度/湿度补偿步进，写 NVS。

---

### 8A.9 `theme_local.c` 事件与小组件设计

Slate（及其它主题同名文件）提供**首页可复用的薄回调**：

| 符号 | 行为 |
|------|------|
| `go_cb` | `user_data` → `hub_ui_go(route)` |
| `room_cb` | `set_room(idx)` → `HUB_ROUTE_ROOM` |
| `scene_cb` | `apply_scene` → refresh |
| `proto_cb` | wifi 则去 NETWORK，否则 toggle proto |
| `arm_cb` / `zone_cb` | 安防；部分 cell 跳 APPLIANCES |
| `lbl` / `btn_go` / `quickbar` | 减少 home 样板代码 |
| `toggle_dev_cb` 等 | 旧式房间设备（Ink 矩阵遗留）；新房间以 widget API 为准 |

**事件数据寿命规则：**

- route / int index：`(void*)(uintptr_t)` 即时值，安全。  
- 情景 id：指向**静态字符串**（`"home"`），安全。  
- 房间 widget：`ud_alloc` 静态池，每次 `hub_build_room_page` 开头 `s_ud_n=0`。

---

### 8A.10 字体与图标在主题中的用法

| API | 用在哪 |
|-----|--------|
| `hub_font()` | 正文、按钮、列表（CJK 优先） |
| `hub_font_clock()` / `_xl` | 时间、大温度数字 |
| `hub_font_symbol()` | `LV_SYMBOL_LEFT` 返回箭头等 |
| `hub_ico_add` | 产品图标；size 常见 18/20/24 |
| `hub_ico_badge` | 带底的圆形/圆角图标座 |
| `hub_clock_label` | 自带 1s timer；对象删除时清 timer |

单位字符串必须用 `HUB_UNIT_C` / `HUB_UNIT_RH_FULL`，且 `snprintf` 用 `"%d%s"`，避免 `"%"` 被当成格式符。

---

### 8A.11 导航与历史（主题页如何「连起来」）

```text
主 pager（可横滑，清 hist）：
  HOME ←→ ROOM ←→ SCENES ←→ ENERGY

下钻（push hist，返回键 / hub_ui_back）：
  HOME/quickbar → SETTINGS → SENSOR_CAL / NETWORK / SCHEDULE / …
  ROOM → ROOM_EDIT →（overlay）类型选择 / MB 编辑
  GATEWAY → …
```

首页房间卡：`room_cb` 写 `room_idx` 再 `go(ROOM)`。  
Wi‑Fi：一律 `HUB_ROUTE_NETWORK`（不要停在 Gateway）。

---

### 8A.12 仿照「做一个新主题」的最小步骤

1. 复制 `ui/themes/slate/` → `ui/themes/mylook/`。  
2. 改 `palette.c` 的 token 与 `.name`。  
3. 改 `theme_card_chrome`（圆角/阴影/边条）。  
4. 改 `home.c` 的分区与文案（保持跳转路由齐全，见 G07）。  
5. `pages_*.c` 继续一行转调 `hub_build_*`（除非要换共享页 IA）。  
6. `app_ui_theme_select.h` 增加枚举并设 `APP_UI_THEME_ID`。  
7. `idf.py reconfigure && build`，刷 **app + storage**。

**不要**为了换皮去改 `hub_room_ui.c` 的 AdaptiveGrid，除非产品控件交互本身要变。

---

## 9. 数据流：UI ↔ 业务

### 9.1 单一真相：`hub_model`

```text
触摸回调 / MQTT / BLE / 总线回读
        │
        ▼
   hub_model_* 修改
        │
        ├─► hub_ui_refresh / notify_soft     （屏）
        └─► app_bus_bridge_notify_*          （可选：出队写现场）
```

控件回调推荐顺序（房间开关）：

```c
hub_model_toggle_widget(room, slot);
hub_ui_refresh();
app_beep_click_if_enabled();
(void)app_bus_bridge_notify_widget(room, slot); /* 无点表则 no-op */
```

### 9.2 总线桥（产品默认路径）

| 文件 | 角色 |
|------|------|
| `app_modbus_map_config.h` | 点表（客户常改） |
| `app_bus_bridge.c` | 写队列 + poll；结果 `gui_task_post_lvgl` → refresh |
| `hub_room_ui.c` | UI 回调末尾 notify |

详见 G01。仿照时：**队列 + 独立任务** 是硬模式，不要在事件里 `vTaskDelay` 等应答。

### 9.3 温湿度

```text
AHT20 ──ui_bg_task──► hub_model.indoor_c / rh ──► 主题首页卡片
```

校准：`main/board/aht20_calib.h`（编译期宏），不是 UI 硬编码偏移（偏移编辑走 `hub_climate_offset` + NVS）。

---

## 10. 资源与图标

| 项 | 约定 |
|----|------|
| 分区 | `storage` SPIFFS，挂载 `/spiffs` |
| LVGL FS | `CONFIG_LV_FS_POSIX_LETTER=83` → 盘符 `S:` |
| 图标路径 | `S:/icons/nt/<name>.png` |
| 加载 | `hub_ico_cache_init()` 启动时解码进 PSRAM |
| 着色 | 白 mask + `lv_img` recolor |
| 烧录 | **必须刷 storage**，否则图标全空 |

仿照新程序：资源走文件系统 + 启动预热，避免每次切页 lodepng。

---

## 11. 仿照落地清单（给新工程用）

把本仓库拆成「可抄模板」时，按下列顺序搭：

### Phase 1 — 能亮、能点

1. BSP：panel + touch + `lvgl_port_add_disp*` / `add_touch`  
2. `lvgl_rt_fill_port_cfg`（核、优先级、INTERNAL 栈）  
3. `app_main`：SPIFFS → display → lock → 简单 `lv_label` → unlock → 开背光  
4. 验证：纯色测试 / 触摸坐标 / 无白闪

### Phase 2 — 壳层

1. `hub_model`（或你自己的 model 单例）  
2. `route` 枚举 + `rebuild_route`（hide → clean → build → refr_now）  
3. `gui_task` 跨线程投递  
4. shell + nav（若需要）

### Phase 3 — 主题包

1. `palette` + `theme_local`  
2. `boot.c` 路由表  
3. `home.c` 读 model 构图  
4. CMake 编译期选主题目录

### Phase 4 — 业务外设

1. 后台 task 采样 → post UI  
2. 总线 bridge：回调只入队  
3. 健康/toast/蜂鸣等反馈

### Phase 5 — 产品化

1. 图标 SPIFFS + 预缓存  
2. 首帧/背光/WDT 启动打磨  
3. I2C 总线门禁（触摸与传感器共存）  
4. 多主题时用 G07 checklist 对齐

---

## 12. 反模式（本仓库明确避免）

| 反模式 | 正确做法 |
|--------|---------|
| LVGL 回调里 `app_modbus_read_*` 并等待 | 改 model + 入队；结果回来再 refresh |
| Wi-Fi 事件里直接 `lv_label_set_text` | `gui_task_post_lvgl` |
| 全局缓存 `lv_obj_t *` 跨 refresh | 每次 rebuild 重建；或只缓存 route/model |
| 主题目录互相引用 | 共享逻辑放 `main/hub_ui` |
| LVGL 栈放 PSRAM | `MALLOC_CAP_INTERNAL` |
| 开背光后再慢慢解码 PNG | 黑屏构建 → 首帧 → 开背光 |
| 同 I2C 上 GT911 与传感器无锁 | `board_tp_i2c_lock` / exclusive |
| 运行时动态换整套主题源码 | 编译期 `APP_UI_THEME_ID` |

---

## 13. 关键源文件索引

| 关心点 | 路径 |
|--------|------|
| 启动编排 | `main/main.c` |
| 显示/触摸 BSP | `components/board_bsp/src/withthewind_board_lvgl_init.c` |
| LVGL 端口调优 | `main/gui/lvgl_rt_tuning.c` |
| 跨线程投递 | `main/gui/gui_task.c` |
| 后台传感 | `main/gui/ui_bg_task.c` |
| 路由/重建 | `main/hub_ui/core/hub_ui.c` |
| 壳 / 手势 | `hub_shell.c` / `hub_nav.c` |
| 主题选型 | `main/app_ui_theme_select.h` |
| 主题金样 | `ui/themes/slate/` |
| 业务模型 | `components/hub_core/include/hub_model.h` |
| 总线桥 | `main/app/app_bus_bridge.c` |
| LVGL Kconfig | `config/sdkconfig.lvgl.defaults` |

---

## 14. 总结：仿照时只记五条（主题视角再加三条）

1. **BSP 把屏挂上，业务不碰 flush。**  
2. **model 是真相，UI 是 model 的投影（整页 rebuild）。**  
3. **主题只画皮，路由与线程规则在 hub_ui / gui_task。**  
4. **LVGL 非线程安全：跨任务必须 post。**  
5. **回调永不阻塞外设总线。**

主题落地再记：

6. **首页才是主题重度页；房间/设置等一律转调共享 `hub_build_*`。**  
7. **外观 = palette token + `theme_card_chrome`；交互密度在 AdaptiveGrid，不在主题目录。**  
8. **每个 builder：`remove_style_all` → flex/grid → 读 model → 事件只改 model + go/refresh。**

按以上约定，可把本工程 LVGL 设计迁到其它 ESP32-S3 + LVGL8 产品：换屏改 BSP，换业务改 model + bridge，换外观加一套 `ui/themes/<id>`（先抄 slate，再改 8A.4 / 8A.3）。
