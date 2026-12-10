# IndustrialVision

IndustrialVision 是面向金属零件表面质量检查的 C++/Qt 桌面软件。V0.1 提供本地图片导入、预览、模拟检测、结果保存和历史查询的可运行闭环。检测结论为演示数据，不执行真实缺陷识别。

## 文档

- [需求文档](docs/requirements.md)
- [架构设计](docs/architecture.md)

## 工程配置

需要 CMake、C++17 编译器和 Qt 6（Core、Gui、Sql、Widgets）。配置并构建：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

运行 macOS 应用：

```sh
open build/IndustrialVision.app
```

运行测试：

```sh
ctest --test-dir build --output-on-failure
```

## VS Code 调试

安装 VS Code 推荐的 C/C++ 和 CMake Tools 扩展后，打开项目根目录，在运行和调试面板选择 **IndustrialVision (Debug)** 并按 F5。启动前会自动配置 Debug 构建并构建应用；断点可直接设置在 `src/` 下的 C++ 源文件中。

部署 macOS 应用所需 Qt 框架和插件，并生成 `.dmg`：

```sh
cmake --build build --target package_macos
```

图片及 SQLite 数据库保存在 Qt `QStandardPaths::AppLocalDataLocation` 对应的应用数据目录中。应用接受 PNG、JPEG 和 BMP；模拟引擎只根据文件名生成演示结果，不分析图像像素。
