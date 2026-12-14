# Project Silicium UEFI：Xiaomi Pad 6 Pro (`liuqin`) · HyperOS 3/4 适配版

**简体中文** · 小米平板 6 Pro（代号 **`liuqin`**，高通 **SM8475** / 骁龙 8+ Gen1）的 UniXNU UEFI 固件仓库。

本仓库 fork 并基于 [document97/uefi-liuqin](https://github.com/document97/uefi-liuqin) 开发（上游派生自 [Chengdong-Yu/uefi-pong](https://github.com/Chengdong-Yu/uefi-pong) 与 [Project Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)），与设备仓库 [qwqaqwqaqwqaq/UniXNU-liuqin](https://github.com/qwqaqwqaqwqaq/UniXNU-liuqin) 配套使用，已在 **Xiaomi Pad 6 Pro 12+256 GB（HyperOS 4.0 / `OS3.0.7.0` 底包）** 上实机引导进入原生 2.8K iPadOS 18.7.10 桌面。

## 本分支已修复的问题

1. **修复 HyperOS 3/4 底包启动时 `FAR 0x0C717008` 同步外部中止（commit `f293e73`）**：
   - HyperOS 3/4 的 ABL/TZ 在 `fastboot boot` 前锁定了 SPMI 通道 `0x217`（PMK8350 `PON_PBS`），原 `PmicDxeLa.efi` 在偏移 `0x12f30` 写入寄存器 `0x0871` 会触发 `Data abort: Synchronous external abort`。
   - 已在 `Platforms/Xiaomi/liuqinPkg/DeviceBuild.py` 的 `PlatformPreBuild()` 中自动将该处 4 字节指令替换为 `nop`（`0xd503201f`），并修复 `.github/workflows/liuqin-uefi.yml` 因 `liuqin.dsc` CRLF 换行导致的 `sed` 匹配失效问题。
2. **新增可靠的一键原厂固件提取工作流（commit `40deb17`、`fc92d18`）**：
   - 新增 `.github/workflows/prepare-stock-v1409.yml`，使用 `aria2c -x 16 -s 16` 先完整拉取小米 `V14.0.9.0.TMYCNXM` OTA 包再本地提取并加密发布至 Release `stock-V14.0.9.0.TMYCNXM`，替代易超时的在线 HTTP Range 逐块读取。

## liuqin 板级配置要点

- **SoC / 架构**：ARM64 / Qualcomm SM8475（Cape）
- **固件卷（FD）**：`0xA7100000` / 3 MiB（位于原厂 UEFI FD 保留窗口内）
- **显示输出**：SimpleFbDxe GOP，原生 `1800 × 2880`（`stride 7200`，帧缓冲 `0xB8000000`）
- **板级目录**：`Platforms/Xiaomi/liuqinPkg`
- **启动集成**：已集成 UniXNU 与 `DarwinBoot`（支持从 `PONGFAT1` ramdisk 容器加载内核与 payload 并交接控制权）
- **启动镜像封装**：`scripts/build-bootimg.py` 将 `gzip(BootShim + FD)` 与原厂 `vendor_boot` 的 Cape SoC DTB 打包为 Android boot image v4 容器（`Mu-liuqin.img`），支持纯内存 `fastboot boot` 与 `boot_a` 固化启动。

> 本仓库仅包含开源固件源码与构建脚本，不包含任何 Apple、小米或高通闭源二进制文件。

## 构建方式与完整教程

### 方式一：GitHub Actions（推荐）
1. 在仓库 `Settings → Secrets and variables → Actions` 设置 `LIUQIN_ARTIFACT_PASSWORD`（≥12 位）。
2. 先运行 Actions → **prepare stock V14.0.9.0**（`.github/workflows/prepare-stock-v1409.yml`），自动提取并加密发布 `stock-V14.0.9.0.TMYCNXM` Release。
3. 运行 Actions → **liuqin UEFI**（`.github/workflows/liuqin-uefi.yml`），下载加密产物 `liuqin-uefi.7z` 并解密得到 `Mu-liuqin.img`。
4. 纯内存验证启动菜单（不刷写任何分区）：
   ```sh
   fastboot boot Mu-liuqin.img
   ```

### 方式二：与 UniXNU-liuqin 联合打包完整 iPadOS 镜像
完整安装教程、一键安装脚本、已知问题与刷入风险说明请查阅设备仓库：
- 设备仓库：[qwqaqwqaqwqaq/UniXNU-liuqin](https://github.com/qwqaqwqaqwqaq/UniXNU-liuqin)
- 详细安装教程：[INSTALL-12G256G.zh.md](https://github.com/qwqaqwqaqwqaq/UniXNU-liuqin/blob/liuqin/docs/INSTALL-12G256G.zh.md)

## 致谢

本仓库基于 [document97/uefi-liuqin](https://github.com/document97/uefi-liuqin)、[Project Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)、[Chengdong-Yu/uefi-pong](https://github.com/Chengdong-Yu/uefi-pong)、Project Mu，以及子模块所引用的 Qualcomm 和 ARM 平台包。

## 许可证

Mu-Silicium 使用 BSD-2-Clause-Patent 许可证，上游 GPL 例外条款见许可证文件。各源码文件保留其 SPDX 标记。
