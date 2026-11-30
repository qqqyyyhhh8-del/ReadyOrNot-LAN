# Ready or Not 局域网联机

这是 [EOS-Reimagined](https://github.com/anishgoyal1108/EOS-Reimagined) 的非官方开发分支，面向《严阵以待》（Ready or Not）的局域网联机与 Windows 伴侣程序。

**适用目标仅限：默认公开版本，版本页面显示日期为 2026年10月14日（2026-10-14）。** 其他分支、旧版和后续更新暂不保证兼容。该日期不是 Steam BuildID，也不代表已经完成实机验证；详见 [适用版本与使用声明](GAME_COMPATIBILITY.md)。

**修改日期：2026-11-30。** 保留上游历史与 GPLv3 许可证；此项目不是上游、游戏开发商或 Epic 的官方发布。修改范围见 [FORK_NOTES.md](FORK_NOTES.md)，依赖许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 本分支增加的功能

- Windows 原生伴侣：查找游戏目录、安装和还原 DLL、列出房间并请求加入。
- 固定端口、指定 `IP:端口` 对等节点以及本机控制通道。
- Connect、Lobby、Sessions、UI 等接口的游戏兼容调整。
- `EOS_RTC` / `EOS_RTCAudio` 实现，以及 miniaudio 音频输入输出和 Opus 编解码集成。

以上为当前源码实现范围；双机联机和实际麦克风播放仍需验证。

## 下载与使用

在 [Releases](https://github.com/qqqyyyhhh8-del/ReadyOrNot-LAN/releases) 下载 `ReadyOrNot-LAN-<tag>-windows-x64.zip` 并完整解压。ZIP 已包含伴侣、EOS DLL、固定版本的 Goldberg `steam_api64.dll`、版本声明、许可和 Goldberg 对应源码；**不需要自行准备 `steam_api64.dll`**。不包含游戏本体或原版专有 DLL。

```text
RoN_LAN_Companion.exe
payload/
  EOSSDK-Win64-Shipping.dll
  steam_api64.dll
GAME_COMPATIBILITY.md
SHA256SUMS.txt
licenses/
sources/goldberg-source.zip
```

1. 关闭游戏，启动伴侣并选择游戏安装目录，设置昵称及端口。
2. 安装前确认原版 DLL 可以备份；伴侣以 `.orig` 后缀保存原件。
3. 房主在游戏中建房；其他玩家通过房间列表或房主的 `IP:端口` 搜房、加入。
4. 恢复原版时关闭游戏，在伴侣中执行还原操作；更新游戏或切换版本前先还原。

伴侣默认将 `eosr.json` 写入 `%LOCALAPPDATA%\eos-reimagined\`；可用 `EOSR_DATA_DIR` 覆盖。本机控制服务只监听 `127.0.0.1:55850..55859`，不要把它暴露到公网。玩家密钥、配置、游戏路径和日志均不应提交。

## SHA256 校验与源码

Release 另附 `ReadyOrNot-LAN-<tag>-source.zip`、`release-manifest.json` 和 `SHA256SUMS.txt`。下载这四个附件后，在同一目录执行：

```bash
sha256sum -c SHA256SUMS.txt
```

Windows PowerShell 可计算所下载 ZIP 的 SHA256，与清单中同名文件的值比较：

```powershell
Get-FileHash .\ReadyOrNot-LAN-ron-v0.1.0-alpha.1-windows-x64.zip -Algorithm SHA256
```

Windows ZIP 内还有逐文件校验清单；`release-manifest.json` 记录源码提交、适用目标和三个二进制文件的哈希。Goldberg 的版本、原始分发来源及固定 SHA256 见 [依赖说明](third_party/goldberg/README.md)。

## 源码目录

- `src/`：SDK 实现；`include/eos/`：EOS API 头文件。
- `companion/`：Windows 伴侣，单独通过 CMake 构建。
- `tests/`：doctest 单元测试、真实 DLL 的 C ABI 集成测试及工具测试。
- `third_party/`：随源码提供的依赖及原始许可，含固定版本的 Goldberg DLL 与对应源码 ZIP。
- `tools/package_ron_release.ps1`：Release ZIP 打包、依赖校验和 SHA256 清单生成。
- `wiki/`：继承自上游的设计规格和文档；分支行为以当前源码和本文为准。

## Windows 构建

需要 CMake ≥3.16、Ninja 和面向 MinGW-w64 的 `clang` / `clang++`。将工具加入 `PATH`，在本仓库根目录的 Git Bash 中执行：

```bash
# SDK DLL 与测试
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build build --parallel
ctest --test-dir build --output-on-failure --timeout 120

# Windows 伴侣
cmake -S companion -B build-companion -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build-companion --parallel
```

产物为 `build/EOSSDK-Win64-Shipping.dll` 与 `build-companion/RoN_LAN_Companion.exe`。伴侣使用 GNU 兼容链接选项，不能直接套用上游 SDK 的 MSVC 构建方式。更换工具链时使用新的构建目录。

## Release 构建

工作流 [release-ron-lan.yml](.github/workflows/release-ron-lan.yml) 使用 MSYS2 CLANG64 构建 Windows x64，运行 CTest，检查编译器运行库依赖，并校验随附 Goldberg 文件后生成两个 ZIP。

- 推送 `ron-v*` 标签会构建并发布；示例：`git tag ron-v0.1.0-alpha.1 && git push origin ron-v0.1.0-alpha.1`。
- 也可在 Actions 中从 `dev` 手动运行，填写同格式标签；默认仅构建，勾选 `publish` 才会发布 Release。
- 带 `-alpha`、`-beta` 等后缀的版本发布为预发布版。发布任务先复核附件 SHA256，再上传附件并公开 Release。
- 本地打包需 PowerShell 7、已构建的两个产物及干净工作区：`pwsh -File tools/package_ron_release.ps1 -Tag ron-v0.1.0-alpha.1 -Revision "$(git rev-parse HEAD)"`。输出位于 `build/ron-release/`，已有非空输出目录不会被覆盖。

## 语音无声排查

语音修复分支的已确认问题、日志筛选和双机验证步骤见 [VOICE_DIAGNOSTICS.md](VOICE_DIAGNOSTICS.md)。

## 验证状态

2026-11-30：Windows 本地 SDK 与伴侣构建通过，CTest **9/9** 通过，包括依赖测试、单元测试、C ABI 集成、追踪与双进程 mesh 测试。

尚未完成当前分支的 Linux、ASan/UBSan、真实双机游戏及麦克风/扬声器验证。每次 Release 的自动化结果以对应 Actions 记录为准；自动化通过不代表全部游戏功能已通过实机测试。

## 许可与致谢

本分支的项目代码以 [GNU GPLv3](LICENSE) 发布；第三方文件保留各自的许可和版权声明，Goldberg 适用 LGPLv3。感谢 EOS-Reimagined 上游及其贡献者，以及 Goldberg、Monocypher、miniaudio、Opus 和 doctest 的维护者。上游的完整介绍与原有致谢保留在 [README.md](README.md)。
