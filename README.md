# GhReleaseBoost · Windows

GitHub Release 加速下载器（Windows 绿色版）。把仓库链接丢进来，自动列出所有 Release 与资产，多源并发测速挑最快镜像下载，断点续传、SHA-256 校验。

## 功能

- **多源加速**：4 个公共镜像 + GitHub 直连，并发 Range 探测，按实测速率排序，慢速自动换源
- **断点续传**：`.part` 文件 + Range 续传，换源不重下
- **完整性校验**：SHA-256 与 Release 声明的 digest 比对，校验失败不换源重试（防篡改）
- **三层降级查询**：API → releases.atom + expanded_assets 网页端点 → 本地缓存
- **智能高亮**：按本机架构（x64 / arm64）给安装包打「推荐本机」标签，其它包照常可下
- **跟随系统深浅色**：Qt Fusion 风格 + 系统配色方案
- **下载管理**：查看 / 打开 / 删除 / 清空已下载文件
- **自更新**：检查本程序自己的 Release，复用同一套下载引擎

## 使用

1. 下载 `GhReleaseBoost-x.y.z-win64.zip`，解压到任意目录
2. 运行 `GhReleaseBoost.exe`（免安装）
3. 粘贴仓库链接，如 `https://github.com/owner/repo`，点「查询」
4. 展开 Release，双击资产下载

## 从源码构建

需要 Qt 6.5+ 与 CMake 3.24+：

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH=<Qt路径>
cmake --build build --config Release
```

云端构建见 `.github/workflows/build-windows.yml`，自动用 windeployqt 收集依赖并打包 zip。

## 许可

仅用于个人便利下载。第三方镜像为社区服务，可用性与安全性不由本项目保证。
