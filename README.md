# JoviWinCE

让兼容的 **ARM Windows CE 6.0 且拥有wifi连接功能的车机**通过手机热点接收 Careasy 无线模式输出的画面，并支持单指点击与拖动。
<img width="4096" height="3072" alt="IMG_20261223_172637" src="https://github.com/user-attachments/assets/4ea7a302-0413-4201-94d1-c23ff3eab932" />
手机运行 Careasy 和已能正常使用的 Jovi InCar，车机运行一个原生 JoviWinCE.exe。本项目调用 Careasy 的 `/careasy/*` 浏览器接口接收 JPEG、在车端解码缩放并回传触控，不依赖车机浏览器，也不修改车机系统分辨率。

**当前正式版本：0.7.4，基于 0.7.3。** 默认对接 Careasy 浏览器模式地址 `10.244.244.149:5678`，只接受 Careasy 默认端口 5678。接入成功后自动全屏并铺满，800×480 车机默认请求 960 档图像。参考设备组合（vivo X200 Pro / Android 17 与一台 800×480 ARM Windows CE 6.0 车机）已通过 Careasy 有线、无线连接实车测试；该结论不外推到其他 ROM、车型或使用场景。

## 下载和文档

- [下载一键整合包](https://github.com/irwinwu/JoviWinCE/releases/download/v0.7.4/JoviWinCE-0.7.4-All-In-One.zip)（含 Careasy 手机 APK 与 JoviWinCE 车机端）；或只下载[车机端设备包](https://github.com/irwinwu/JoviWinCE/releases/download/v0.7.4/JoviWinCE-0.7.4-wince-arm.zip)。完整解压到可写的 SD 卡或 U 盘。0.7.4 为当前版本。
- [详细使用说明](docs/使用说明.md)：联网、连接、显示设置、日志及排查步骤。
- [架构与原理](docs/架构与原理.md)：模块划分、线程协作、协议状态机、解码缩放与窗口策略。
- [构建说明](docs/构建说明.md)：开发者编译和生成设备包的方法。
- [验证范围](docs/验证范围.md)：已测行为与尚未验证的限制。

GitHub 的“Download ZIP”是源代码包，需要编译后才能运行。首次使用默认填入 Careasy 地址 `10.244.244.149:5678`；也可改成手机当前显示的地址，连接后会保存。

## 功能

- 启动时读取 WinCE 桌面和实际窗口尺寸，自动安排控件、画面和触控坐标。
- 每次连接成功收到首帧后，自动进入全屏并选择“铺满”；返回操作栏后仍可手动切换“等比”或“铺满”。
- 全屏只保留右下角的小灰色返回角标。
- 窗口保持置顶；倒车影像或空调面板暂时覆盖时不停止接收或清空画面，遮罩关闭后返回投屏界面。
- 数字键盘支持点、冒号与退格，连接地址可保存供下次使用。
- 固定使用 Careasy 浏览器模式端口 5678；支持裸 IPv4、`IP:5678` 和 `http://IP:5678/`。
- 单指点击与拖动；只有实际显示且足够新鲜的画面允许反控。
- 自动选择 JPEG 请求尺寸，也可通过配置降低取图档位。
- 连接与渲染日志、只读网络诊断，便于排查不同 ROM 的兼容性。

## 架构概览

JoviWinCE.exe 是单进程 WinCE 原生程序：主线程负责窗口、布局、绘制和输入事件；工作线程通过动态加载的 WinINet 轮询 Careasy `/careasy/*` 接口，在车端完成 JPEG 解码与 RGB565 缩放，并按实际显示区域回传归一化触控。完整流程、状态机、窗口策略与日志边界见[架构与原理](docs/架构与原理.md)。

## 使用条件

| 项目 | 要求或状态 |
| --- | --- |
| 车机 | ARM Windows CE 6.0；当前 EXE 是 ARM/Thumb 目标，不能直接用于 x86、Android 或 Linux |
| 系统组件 | GDI、COREDLL 和具有所需 HTTP 接口的 WinINet；裁剪 ROM 可能缺少组件 |
| 显示范围 | 横屏宽 320～1920、高 240～1200；竖屏另允许宽 240～319、高至少 320，最大 2,304,000 像素。这是代码支持范围，不代表每个型号已实测 |
| 手机 | Careasy 浏览器模式与原厂车联系统本来就能正常出画和触控 |
| Careasy | 当前按 `/careasy/*` 浏览器接口适配，其他版本可能需要调整 |
| 网络、声音 | 手机与车机之间已经连通的本地网络，通常为车机连接手机热点 ，声音则是手机连接车机蓝牙|
| 已测组合 | vivo X200 Pro / Android 17、一台 ARM WinCE 6.0 车机（800×480）已通过 Careasy 有线与无线连接及当前窗口策略实车测试；其他组合仍需自行验证 |

本程序不提供 Wi-Fi 扫描、密码输入或自动关联功能。请先通过 365car 让车机连接手机热点；首次保存热点、更换热点或重启后网络丢失时，需要再次进入 365car 联网。音频沿用手机或原车蓝牙；本项目没有接管音频、通话和麦克风。请在停车状态下安装、配置和测试。

## 立即下载

**[下载 JoviWinCE 0.7.4 一键整合包（Careasy 手机 APK + JoviWinCE 车机端）](https://github.com/irwinwu/JoviWinCE/releases/download/v0.7.4/JoviWinCE-0.7.4-All-In-One.zip)**

解压 `JoviWinCE-0.7.4-All-In-One.zip` 后进入 `JoviWinCE-0.7.4/` 文件夹，即可直接使用：

1. 手机安装 `Careasy-1.0.6.apk`，在 Careasy 首页选择“无线连接”。
2. 将 `JoviWinCE` 文件夹里的全部文件复制到车机同一目录（包含 `JoviWinCE.exe`、`GSFinder.exe`、`image-edge.txt` 等），在车机上运行 `JoviWinCE.exe`。
3. 如果车机无法直接打开程序目录，先运行同目录的 `GSFinder.exe`，用它找到并启动 `JoviWinCE.exe`。`GSFinder.exe` 是第三方 WinCE 文件管理器，仅作为浏览和启动辅助工具，不参与投屏链路。
4. 先看包内的 `使用说明.txt`，按步骤连接手机热点和 Careasy。

整合包内的车机端目录叫 `JoviWinCE/`；如果你同时下载了 Careasy 整合包，它的车机端目录叫 `Careasy/`，两者不要混放。

只下载车机端：[`JoviWinCE-0.7.4-wince-arm.zip`](https://github.com/irwinwu/JoviWinCE/releases/download/v0.7.4/JoviWinCE-0.7.4-wince-arm.zip)（同样附带 `GSFinder.exe`）。也可以进入 [Releases 页面](https://github.com/irwinwu/JoviWinCE/releases/latest) 下载全部文件和 `SHA256SUMS.txt`。

## 快速开始

1. 手机打开蓝牙，车机手机蓝牙连上，手机再打开 Careasy，开启无线连接模式并确认手机显示的端口为 5678。先在手机检查 Jovi 画面与触控。手机端走到下图的第4步后，再打开热点。<img width="4050" height="1800" alt="IMG_20261223_175643" src="https://github.com/user-attachments/assets/55f9ee99-be62-4554-b3bb-1d9fd841426e" />

2. 打开手机热点，车机自带的wifi设置界面连接手机热点。首次使用、更换热点或车机重启后网络丢失时，先通过自身车机的设置Wi-Fi连接保存并连接该热点。<img width="4080" height="3072" alt="IMG_20261223_172258" src="https://github.com/user-attachments/assets/de48efa8-392f-4531-b318-727a34a6761b" />

3. 车机运行 JoviWinCE.exe，核对地址栏。默认是 `10.244.244.149:5678`；只输入 IP 也会自动使用 5678，其他端口会被拒绝。
4. 点击“连接”，一般自动加载出画面了，需要时再点“开始投屏”。同一会话不要同时连接其他浏览器或接收端。<img width="4096" height="3072" alt="IMG_20261223_161015" src="https://github.com/user-attachments/assets/fbd8eec2-28b7-4d11-b2fb-9f924bb9f5fb" />

5. 接入 Careasy 并成功收到首帧后，自动全屏并铺满，无需再点击“铺满”和“全屏”。等待手机确认或连接失败时保留操作栏。<img width="4080" height="3072" alt="IMG_20261223_180057" src="https://github.com/user-attachments/assets/ad526e92-8f1e-465f-99dc-94319d3242c8" />

6. 全屏时轻点最右下角的小灰色“┘”角标返回操作栏。结束时点击“断开”或“退出”。<img width="4080" height="3072" alt="IMG_20261223_172741" src="https://github.com/user-attachments/assets/b9f5ea59-bfb7-4434-ba29-2c2af722a4ce" />


请保持 Jovi 在已知触控正常的状态；若手机端自身就存在触控偏移，先恢复手机端设置，车端无法修复来源映射。

## 分辨率与清晰度

车机显示尺寸、手机车联画布和 Careasy 输出 JPEG 尺寸是三个概念。程序按系统客户区显示，不会把 800×480 面板改造成 1280×768 面板。

例如收到 1280×720，在 800×480 客户区中，等比为 800×450、上下各 15 像素黑边；铺满为 800×480，相对纵向拉长约 6.7%。两种方式都保留完整内容、不裁切。来源与屏幕比例不同时，无法同时满足完整内容、原比例和零黑边。

默认 image-edge.txt 内容为 auto，按车机客户区长边约 1.2 倍选择 960、1280 或 1600 档；800×480 客户区默认请求 960。也可填写 800、960、1280、1600，退出并重启生效。Careasy 会在 320～1920 范围内按手机实现处理长边并保留来源比例，实际输出以手机返回为准；它不能从车端远程改变 Jovi 画布。更高取图档位可能保留更多缩小前细节，也增加运算量，不能增加屏幕本身的像素。WinINet 在单次会话内复用手机连接；网络错误时关闭连接并由下一次请求重建。

## 常见问题

| 现象 | 优先检查 |
| --- | --- |
| EXE 无法运行 | ARM/WinCE 版本、缺失 DLL、可用内存；不要覆盖系统 DLL |
| 连不上手机 | 查看 `connection.log` 和网络诊断；确认手机热点已开、车机已通过wifi联网并与手机同网段，Careasy 浏览器模式端口为 5678 |
| 其他接收端占用或被拒绝 | 正常断开其他接收端，在手机检查会话后重新连接 |
| 上下黑边 | 比例差异；选择合适的手机画面预设或铺满模式 |
| 图标和文字变形 | 铺满会拉伸，等比可保持原比例 |
| 手机本机也点不准 | 先恢复手机端正常配置，车端不能保证修复来源映射 |
| 停顿或解码慢 | 尝试 960 取图档位或者降低投屏画质和帧率，并比较车机程序和手机app两份日志；网络、手机和车端运算均可能影响延迟 |
| 全屏后找不到设置 | 轻点屏幕最右下角灰色角标 |

分享日志前自行检查并遮盖不希望公开的 IP、设备、网卡等信息。详见[完整说明](docs/使用说明.md)。

## 如果能帮助到你的车机实现车载投屏互联，能请我喝一杯咖啡吗？
<img width="652" height="888" alt="IMG_20261223_095743" src="https://github.com/user-attachments/assets/384f76f6-ae15-4aba-922e-041bee7502d3" />

## 开发和许可

源码为 C，构建需要外部 WinCE 交叉工具链。推荐按[构建说明](docs/构建说明.md)使用 LLVM；CeGCC Makefile 作为未完成实编译验证的备用入口保留。

编译后运行以下命令，生成只包含明确允许文件的设备包：

~~~sh
python3 scripts/package_release.py --version 0.7.4
~~~

本项目是独立接收器，并非vivo或 ZCarlink 的官方产品。JoviWinCE 仓库和仅车机端设备包不包含 Careasy APK、手机端反编译文件、原厂组件或认证材料；一键整合包原样附带 Careasy 官方发布的 `Careasy-1.0.6.apk`，手机端源码与许可边界见 [irwinwu/Careasy](https://github.com/irwinwu/Careasy)。兼容接口没有第三方稳定性承诺，应用升级可能造成不兼容。

原创源码采用 [MIT License](LICENSE)。JPEG 解码器来自 [EVOL-Z/ZCarlink](https://github.com/EVOL-Z/ZCarlink)，保留其 MIT 许可；构建链接的 compiler-rt 辅助代码使用 Apache-2.0 WITH LLVM-exception。详见 [THIRD_PARTY.md](THIRD_PARTY.md)，第三方文件保持各自许可。
