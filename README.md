# CardputerScope — 示波器式物理仪表台

把 Cardputer ADV 的 56 个按键变成一台仪器的前面板：**每个键位置固定、语义固定，按下即生效，不进任何菜单**。屏幕只做两件事——画波形、显示读数。

## 四个模式

| 模式 | 切换 | 输入源 | 功能 |
|------|------|--------|------|
| 示波器 OSCILLOSCOPE | Fn+1 | 麦克风 | 实时波形、V/div、时基、触发、平均 |
| 频谱仪 SPECTRUM | Fn+2 | 麦克风 | 128 点 FFT、峰值保持、dB/div |
| 频率计 FREQUENCY | Fn+3 | 麦克风 | 频率、周期、占空比、Vpp、Vrms |
| 信号发生器 SIGNAL GEN | Fn+4 | 扬声器/耳机口 | 正弦/方波/三角/锯齿，100Hz–5kHz |

## 烧录

### 依赖库（Arduino IDE 库管理器安装）

- **M5Unified** ≥ 0.2.8
- **M5GFX** ≥ 0.2.10
- **M5Cardputer** ≥ 1.1.0

### 板卡配置

1. 文件 → 首选项 → 附加开发板管理器网址：
   `https://m5stack.oss-cn-shenzhen.aliyuncs.com/resource/arduino/package_m5stack_index.json`
2. 开发板管理器搜索安装 **M5Stack**
3. 选择开发板：**M5Cardputer**（FQBN `m5stack:esp32:m5stack_cardputer`）
4. PSRAM：**Disabled**（ADV 无需 PSRAM）

### 已实测通过的环境（2026-11-30）

本固件已在真实 Cardputer ADV 上编译并烧录验证：

- arduino-cli `1.6.0`
- 核心 `m5stack:esp32@2.1.4`（FQBN `m5stack:esp32:m5stack_cardputer`）
- 库 `M5Unified 0.3.1` / `M5GFX 0.3.1` / `M5Cardputer 1.1.1`
- 编译结果（v1.2）：**541173 字节（41% Flash）**，静态 RAM 8%（约 28KB），零告警
- 运行时另从堆分配一块 240×135×2 = **64KB 全屏离屏缓冲**（可用堆约 299KB，充裕）
- 设备：ESP32-S3 rev0.2，USB Serial/JTAG（VID `303A` / PID `1001`）

> 关于核心版本：`3.3.x` 依赖 400MB+ 的 GitHub 工具链大文件，国内网络常下载失败；
> `2.1.4` 工具链较小且可下载，M5Cardputer 库在此版本上完全支持。**推荐用 2.1.4。**

### 烧录注意事项（USB Serial/JTAG 专有坑）

Cardputer 用 ESP32-S3 原生 USB CDC，不是 CH9102 串口芯片。arduino-cli 默认的
`upload`（921600 波特 + stub）会报 `No serial data received`。**必须绕过 stub**：

```bash
esptool.exe --chip esp32s3 --port COM6 --baud 115200 --no-stub \
  --before default_reset --after hard_reset write_flash -z \
  --flash_mode dio --flash_freq 80m --flash_size 8MB \
  0x0      CardputerScope.ino.bootloader.bin \
  0x8000   CardputerScope.ino.partitions.bin \
  0xe000   boot_app0.bin \
  0x10000  CardputerScope.ino.bin
```

`build/` 目录里已保留全部产物（`.bin` / `.elf`），可直接复用。出现 `Hash of data verified`
即写入成功。启动日志里的 `E (448) I2S: ... port 1 has not installed` 是关闭扬声器时的
无害提示，不影响麦克风采集。

> **注意**：麦克风与扬声器在硬件上互斥。切换到信号发生器模式时固件会自动关闭麦克风、
> 开启扬声器；切回其他模式时反向切换。这是正常行为。

## M5Burner 网页版发布（WebBurner）

固件已上传到 [M5Burner 开发者后台](https://burner.m5stack.com/developer)，条目信息：

| 字段 | 值 |
|------|-----|
| 固件名称 | CardputerScope 口袋音频示波器 |
| 版本 | 1.2 |
| 分类 | Tools / Audio & Media |
| 适配设备 | Cardputer ADV |
| 封面图 | `ui_preview.png`（四模式真实显存截图 2×2 总览） |
| 固件包 | `CardputerScope-v1.2-MERGED.bin`（607072 字节） |
| 项目链接 | 留空（非必填，暂无公开仓库） |
| 可见性 | **私有**（默认，对其他用户不可见；如需公开要在后台切换并等审核） |

描述与版本说明均为 Markdown，含四模式表格、按键面板、测试方法、硬件边界。

### 固件包必须是 merged 完整镜像

M5Burner / WebBurner 把上传的单个 `.bin` **从 0x0 开始整片写入**。只传
`build/CardputerScope.ino.bin`（app-only）会让 ROM 在 0x0 找不到 bootloader，
直接变砖（`Invalid image block, can't boot`）。必须用 esptool 把四段合成一个文件：

```bash
esptool.exe --chip esp32s3 merge_bin \
  -o CardputerScope-v1.2-MERGED.bin \
  --flash_mode dio --flash_freq 80m --flash_size 8MB \
  0x0      build/CardputerScope.ino.bootloader.bin \
  0x8000   build/CardputerScope.ino.partitions.bin \
  0xe000   <core>/tools/partitions/boot_app0.bin \
  0x10000  build/CardputerScope.ino.bin
```

产物 607072 字节；首字节应为 `0xE9`（ESP image magic），`0x10000` 处同样是 `0xE9`。
`merge_bin` 会提示 `protected with a hash checksum, so not changing the flash size setting`
——这是正常的：bootloader 编译时已带正确的 8MB 配置，不要改它。

之后在 WebBurner 里选 Cardputer ADV → 该固件 → 写入设备即可，无需手动指定分区地址。

## 界面设计（v1.2 重做）

四个模式各有一套主题色，切换时整块面板换色：

| 模式 | 主题色 | 主视觉 |
|------|--------|--------|
| 示波器 | 薄荷绿 | 连续折线波形 + 到中轴的暗色填充，HUD 徽章显示档位/时基/触发 |
| 频谱仪 | 天蓝 | 32 根柱（64 bin 合并）、亮色顶帽、峰值保持横线、0–8kHz 刻度带 |
| 频率计 | 琥珀 | 大号频率数字 + PERIOD/DUTY/Vpp 三张读数卡片 + 输入电平条 |
| 信号发生器 | 紫 | 波形类型选择器 + 两周期波形预览 + 大频率数字 + OUTPUT 状态胶囊 |

统一框架：20px 顶栏（模式指示块 / 名称 / RUN·HOLD 或 ON·OFF 胶囊 / 电池）、
82px 绘图区（网格 + 悬浮 HUD）、28px 底栏（3×2 按键图例胶囊）。
配色是一套深蓝黑底 + 冷暖主题色的 RGB565 常量，不再是基础 16 色。

相比 v1.0 的主要改动：

- **波形从「逐列 1px 断点」改成连续折线**，并加了到中轴的填充，不再像虚线
- 全屏不再只有 6px 小字，频率/发生器用 size 2–3 大数字
- 频率计和发生器原本大片空白，现在有卡片、选择器、预览图和状态胶囊
- 删掉逐列擦除旧线的逻辑（有全屏离屏缓冲后已无必要，`g_prevY/g_prevH` 一并移除）

`ui_preview.png` 是四个模式从设备显存回传后还原的**真实截图**（2×2 总览，非设计稿）。

### 串口截图命令（调试用）

固件在串口 115200 上响应两个命令，用于无屏幕时验证界面：

| 发送 | 作用 |
|------|------|
| `1` `2` `3` `4` | 切到示波器 / 频谱 / 频率计 / 信号发生器 |
| `s` | 回传当前帧：4 字节 `SCP1` 头 + 64800 字节 RGB565（240×135，**大端序**） |

`tools/frame_to_png.py` 把单帧还原成 PNG，`tools/frame_grid.py` 把四帧拼成 2×2 总览。
两者只用 Python 标准库，不需要 Pillow 或 pyserial。

## 显示实现（v1.1 修订，别再改回去）

**横屏**：`setup()` 里显式 `M5.Display.setRotation(0)`。M5GFX 对 Cardputer 的默认
rotation=0 就是横屏 240×135；v1.0 里那句 `if (width > height) setRotation(^1)`
是错的，会把横屏掰成竖屏 135×240，而绘制代码按 240×135 写，结果画面旋转且右侧被裁切。

**无闪烁**：所有绘制先写入一块 `M5Canvas` 全屏离屏缓冲（240×135 RGB565），整帧
完成后一次 `pushSprite(0,0)` 推送到屏幕。这样屏幕上永远只出现完整帧，看不到
"擦除 → 重画"的中间态。v1.0 是逐帧 `fillRect` 直接写显存，加上
`M5.Display.display()` 在无 framebuffer 时是空操作，所以明显闪烁。

两个容易踩的库细节：

- `M5Canvas(parent)` 构造函数会强制 `_psram = true`，而本板卡配置 `PSRAM = Disabled`，
  直接 `createSprite()` 会失败。**必须先 `setPsram(false)`** 改用内部 RAM。
- 用了离屏缓冲后，启动画面和清屏都必须主动 `pushSprite` 才会显示，不能依赖 `display()`。
- 电池读数已降频到每 30 帧一次，避免每帧 I2C 阻塞与读数抖动。

开机时串口（115200）会打印自检，之后每 50 帧一行心跳，可用来确认显示初始化与主循环：

```
[Scope] rotation=0 panel=240x135 canvas=OK 240x135 buf=0x3fcXXXXX
[Scope] frame=50 rot=0 panel=240x135 canvas=OK 240x135
[Scope] frame=100 rot=0 panel=240x135 canvas=OK 240x135
```

`rot=0` + `panel=240x135` 表示横屏生效；`canvas=OK` 表示离屏缓冲分配成功；
`frame` 递增表示主循环没卡死。若显示 `canvas=FAIL`，说明内存不足，需检查 PSRAM 配置。
（M5Unified 的 `serial_baudrate` 默认是 0，固件里已显式设为 115200 才会输出这些日志。）

## 键位速查

### 全局

| 按键 | 功能 |
|------|------|
| Fn+1 / 2 / 3 / 4 | 切换示波器 / 频谱 / 频率计 / 信号发生器 |
| Space | 前三个模式：RUN/HOLD；信号发生器：OUTPUT ON/OFF |
| Z | 复位当前模式参数 |

### 示波器模式

| 按键 | 功能 |
|------|------|
| `1`–`9` `0` | V/div 档位 1–10（2mV → 5V） |
| `-` / `=` | V/div 减 / 加 |
| `Q` `W` `E` `R` `T` `Y` | 时基 1ms / 2ms / 5ms / 10ms / 20ms / 50ms |
| `A` / `S` / `D` | 触发模式 AUTO / NORM / SINGLE |
| `F` | 切换上升沿 / 下降沿触发 |
| `G` / `H` | 触发电平 −8 / +8 |
| `J` | 5 点滑动平均开关 |

### 频谱仪模式

| 按键 | 功能 |
|------|------|
| `1`–`9` `0` | dB/div 档位 |
| `A` | 峰值保持开关 |
| `Q` | 清除峰值 |

### 信号发生器模式

| 按键 | 功能 |
|------|------|
| `1`–`6` | 频率 100 / 200 / 500 / 1k / 2k / 5k Hz |
| `Q` / `W` / `E` / `A` | 正弦 / 方波 / 三角 / 锯齿 |
| Space | 开启 / 关闭输出 |

## 技术边界（重要）

- **这不是实验室级示波器**。ESP32-S3 无片上 ADC 直连前端，输入来自 ES8311 音频编解码器的 MEMS 麦克风，采样率固定 16kHz，有效带宽 ~8kHz（奈奎斯特）。
- 测量值（Vpp/Vrms）是 **16-bit PCM 归一化后的相对单位**（满量程 1.0），不是绝对电压。要做真实电压测量需外接 ADC（如 Grove ADS1115）并重新标定。
- 频谱分辨率：128 点 FFT @ 16kHz → 125Hz/bin，0–8kHz 共 64 bin。
- 频率计用过零检测，适合 50Hz–4kHz 的清晰周期信号；噪声大时读数会跳。
- 信号发生器通过 playRaw 循环播放预生成波形表，48kHz 采样率；改变频率或波形时会先 stop 再重新 start，有极短静音。

## 后续可扩展的方向

- 把 FFT 点数提到 256（内存够，分辨率翻倍到 62.5Hz/bin）
- 加 SD 卡波形存储（按 `M` 键保存当前帧为 CSV）
- 用 BMI270 做振动频谱（读取 IMU 替代麦克风输入）
- 做和弦键位：Fn+多键组合成快捷操作（速录机思路）
- 外接 ADS1115 做真实 0–3.3V 电压测量

## 许可

MIT
