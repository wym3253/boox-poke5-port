# BOOX Poke5 的 LineageOS 移植

在国版 BOOX Poke5 上运行 LineageOS 23.2（Android 16）。官方内核和 vendor 保持不变，只替换 system，用一个小垫片让官方合成服务继续刷新墨水屏。

*LineageOS 23.2 GSI on the BOOX Poke5 (QCS2290), keeping the stock kernel and vendor. A small `LD_PRELOAD` shim makes the stock composer drive the e-ink panel. Documentation is in Chinese.*

> [!WARNING]
> - 刷机会清空全部数据，也可能变砖。Poke5 没有已知的按键能进 EDL，动手前先准备一根 9008 线并[验收](docs/09-9008线与还原.md#验收)。
> - `boot/make_boot.py` 生成的是**调试用** boot：adb 不需要授权，adb shell 可以直接取得 root。任何人插上线就能控制设备，不要用于日常。
> - 垫片里的地址只对国版固件 **4.0.2（build 10749）** 有效，其他版本会自动停用，屏幕不会刷新。

## 现状（2026-12-28）
| 项目 | 状态 |
|---|---|
| 屏幕、触摸、多指缩放、前光 | ✅ |
| 电源键、皮套、深度休眠 | ✅ 熄屏待机约 6.8 mA |
| Wi-Fi（5 GHz）、蓝牙音频 | ✅ |
| 充电、存储卡识别、时钟 | ✅ |
| 冷暖光调节、麦克风、OTG、USB-C 耳机 | 未测 |
| 连续使用一小时 | 未测 |

详情见[硬件测试](docs/05-硬件测试.md)。

## 工作原理
官方系统每出一帧，都会用私有命令告诉合成服务该刷新哪里。通用系统不发这个命令，所以画面照常合成，屏幕却不动。

1. **垫片**（[`epdcshim.c`](module/epdcshim.c)）装进官方合成服务，在每帧提交前补发一条刷新。
2. **`booxd`**（[`booxd.c`](module/booxd.c)）转发前光亮度，并在亮屏时恢复触摸供电。
3. **面板波形**要从官方固件取出，放进 system 镜像，否则内核会改用另一种屏幕的波形。

## 路线
| 路线 | 内容 | 状态 |
|---|---|---|
| A | LineageOS 23.2 GSI + 官方内核和 vendor + Magisk 垫片 | 日常可用，即本仓库现在的内容 |
| [B](docs/07-B路线-源码系统.md) | 自己编译的 LineageOS 23.2 + 官方内核和少量修改的 vendor | 方案，9008 线验收后**先做它** |
| [C](docs/08-C路线-源码内核.md) | LineageOS 24.0 + 6.18 源码内核 + 自编 vendor | 方案，长期目标；内核实验可与 B 穿插做 |

B 和 C 都不需要 GSI。

## 文档
| 文件 | 内容 |
|---|---|
| [01 设备与固件](docs/01-设备与固件.md) | 硬件、分区、固件版本，为什么选 10749 |
| [02 刷新接口](docs/02-刷新接口.md) | 反编译还原的刷新路径、模式编码和波形 |
| [03 安装步骤](docs/03-安装步骤.md) | 从官方系统到 LineageOS 的完整流程 |
| [04 问题与修复](docs/04-问题与修复.md) | 遇到过的故障、原因、检查方法 |
| [05 硬件测试](docs/05-硬件测试.md) | 已测结果和剩余项目 |
| [06 后续工作](docs/06-后续工作.md) | 现有系统还能优化的地方 |
| [07 B 路线](docs/07-B路线-源码系统.md) | 自己编译系统，保留官方内核，去掉 GSI 和 Magisk |
| [08 C 路线](docs/08-C路线-源码内核.md) | 内核和 vendor 也自己编译，附屏幕链路规格 |
| [09 9008 线与还原](docs/09-9008线与还原.md) | 不靠 adb 进 EDL、备份、还原，三条路线共用的退路 |

## 目录
| 目录 | 内容 |
|---|---|
| `boot/` | 生成调试用 boot：开机脚本、开机日志程序和读取工具 |
| `super/` | 生成 super：取出面板波形、写进通用镜像、替换 system |
| `module/` | 垫片、`booxd` 和 Magisk 模块；`files/` 是模块里原样安装的文件 |
| `tools/` | 解密和解包固件、查询官方更新、恢复内核符号；`ebcctl/` 是屏幕驱动的调试工具和接口定义 |
| `checksums/` | 所用官方文件的 SHA-256 |
| `docs/` | 文档 |
| `local/` | 只在本机，不进 git：固件、设备备份、EDL 工具、编译器和生成物 |

仓库**不含**官方固件、专有库、面板波形和 EDL 程序，需要从自己的设备或官方更新包取得。

## 来源与许可
- 垫片的整屏画面保护来自 [jonaseck2/boox-note5](https://github.com/jonaseck2/boox-note5)（Apache-2.0），其余按 Poke5 重写。
- 整个仓库以 [Apache-2.0](LICENSE) 发布，来源说明见 [NOTICE](NOTICE)。
- 许可证不涵盖官方固件和其中的专有文件，它们归各自的权利人所有。
- 本项目与 ONYX、LineageOS 官方无关。
