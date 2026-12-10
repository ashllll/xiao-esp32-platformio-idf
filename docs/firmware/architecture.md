# 固件架构

## 目录职责

```text
src/                 应用入口（main.c：LED 心跳 + 环境自检；app_ui.c：S3 LUMEN 屏幕与采样任务）
include/             板级公共头文件（xiao_pins.h）
components/          ESP-IDF 自定义组件
  xiao_board/        板级支持：用户 LED 与板级信息 API（首个外设组件的参照）
  xiao_env/          SHT40 与 ENS160 驱动和纯解码（共用 I²C 总线、独立故障状态）
  lumen/             内置 vendor 的单色屏 UI 框架 LUMEN（AGPL-3.0，见 NOTICE）
docs/                项目文档（peripherals/_template.md 为外设页模板，不参与构建）
platformio.ini       开发板环境与构建配置
sdkconfig.defaults   可复现的 ESP-IDF 默认配置
sdkconfig.flash-4mb  C3/C6 的 4 MB Flash 配置
sdkconfig.xiao-esp32s3  S3 的 8 MB Flash 与 Octal PSRAM 配置
```

固件版本在根目录 `CMakeLists.txt` 中设置，变更记录见 `CHANGELOG.md`。发布新版本时同步更新 `PROJECT_VER`、`CHANGELOG.md` 和 Git Tag。

外围设备驱动建议放入 `components/<device>/`，并复制 `docs/peripherals/_template.md` 建立 `docs/peripherals/<device>.md`。公共 API 放在组件的 `include/` 中。

## 启动路径

```mermaid
sequenceDiagram
    participant IDF as ESP-IDF
    participant App as app_main
    participant Board as xiao_board
    participant UI as app_ui（仅 S3）
    participant Env as xiao_env
    participant HW as GPIO/Flash/I²C
    IDF->>App: 调用 app_main()
    App->>Board: xiao_board_validate()
    Board->>HW: 校验芯片系列和 Flash；S3 校验 PSRAM
    App->>Board: xiao_board_init()
    Board->>HW: 配置用户 LED（若存在）
    App->>App: 输出板名、容量、默认总线引脚和 READY 标志
    App->>UI: xiao_app_start()
    UI->>Env: 创建共享 I²C 总线并探测 SHT40/ENS160/SSD1306
    UI->>UI: 启动 LUMEN UI 任务（每秒采样并渲染 OLED）
    loop 每秒
        App->>Board: 切换 LED（若支持）
        App->>App: 输出 heartbeat
    end
```

启动时先校验芯片、Flash 和 S3 PSRAM，自检成功后输出 `XIAO_RUNTIME_READY version=1`。S3 环境随后启动板载环境屏，C3/C6 继续执行心跳任务。显示任务启动失败时记录错误并继续心跳。

## 板级支持 API

`components/xiao_board/include/xiao_board.h` 暴露：

| API | 作用 | 失败行为 |
|---|---|---|
| `xiao_board_name()` | 返回编译目标的可读板名 | 不失败 |
| `xiao_board_has_user_led()` | 判断该板型是否有应用可控用户 LED | 不失败 |
| `xiao_board_validate(out)` | 读取实际芯片/Flash/PSRAM 并与配置基线核对 | 芯片、容量不符或 S3 PSRAM 未初始化时记录详情并返回错误 |
| `xiao_board_init()` | 初始化板级资源（幂等，重复调用安全） | GPIO 错误以 `esp_err_t` 返回 |
| `xiao_board_is_initialized()` | 查询 `xiao_board_init()` 是否已完成 | 不失败 |
| `xiao_board_led_set(on)` | 设置低电平有效 LED（自旋锁保护） | 无 LED 时返回 `ESP_ERR_NOT_SUPPORTED` |
| `xiao_board_led_toggle()` | 切换 LED（自旋锁保护） | 无 LED 时返回 `ESP_ERR_NOT_SUPPORTED` |

C3 基础版的 `XIAO_USER_LED` 为 `-1`，因此初始化成功但 LED API 不支持；应用不应把这当成板卡故障。

`xiao_board_diagnostics_t` 保留实测的 Flash、PSRAM 容量与 PSRAM 初始化状态。应用应根据 `xiao_board_validate()` 的返回值决定是否进入业务任务，不要只打印错误后继续运行。

## S3 扩展板环境屏

`src/app_ui.c` 在同一个 FreeRTOS 任务中采样并刷新板载 SSD1306。SHT40、ENS160 和屏幕共享 D4/D5 的 I²C 总线。任务栈为 4096 字节，优先级为 5。每秒采样一次，LUMEN 的刷新回调按页发送有变化的像素。屏幕写入失败后，下一个采样周期会重试初始化并重绘整屏。

每个传感器独立报告有效性。无效样本显示占位符，ENS160 预热或首次启动期间仍显示有效的 SHT40 温湿度。界面使用摄氏度、相对湿度百分比、AQI、ppb 和 ppm，并用大字给出 AQI-UBA 1–5 对应的结论词（EXCELLENT 到 UNHEALTHY），ENS160 未就绪时改用 WAITING/WARM-UP/STARTUP/INVALID/ERROR/OFFLINE。测量值仅送往板载 OLED。

## 组件设计规则

- 一个组件负责一个设备或一个清晰领域，不把 Wi-Fi、传感器和 UI 混在同一驱动。
- 公共头文件只暴露稳定类型和函数，芯片寄存器/总线细节留在 `.c` 文件。
- 创建函数接收配置并返回 handle；释放函数能够处理部分初始化状态。
- 超时、重试和恢复策略由调用方可配置，不在底层无限阻塞。
- 日志不输出 Wi-Fi 密码、令牌、证书私钥或设备密钥。
- 组件 `CMakeLists.txt` 明确列出 `REQUIRES`/`PRIV_REQUIRES`，不依赖偶然的传递依赖。

## FreeRTOS 边界

ESP-IDF 已集成 FreeRTOS。任务间通过 queue、event group、notification 或受保护的共享状态通信；中断中只做最小工作，把耗时处理交给任务。为每个任务记录：栈大小、优先级、阻塞点、看门狗要求和退出方式。

短临界区（如 GPIO 读-改-写）使用 `portMUX_TYPE` 自旋锁和 `portENTER_CRITICAL`/`portEXIT_CRITICAL`。参见 `xiao_board_led_set()` 和 `xiao_board_led_toggle()` 的实现：共享状态 `s_led_on` 的读取和更新在同一临界区内完成，避免 TOCTOU 竞态。

只有 S3 是双核。共享代码不能假设 C3/C6 也能做同样的核心绑定；优先让调度器分配任务，确有测量证据时再使用 affinity。
