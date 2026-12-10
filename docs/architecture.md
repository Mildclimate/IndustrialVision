# IndustrialVision 架构设计

**文档状态：** V0.1 初始实现基线  
**目标：** 记录已落地的最小业务闭环结构和仍待验证的扩展边界。

## 1. 总体架构

采用模块化分层的逻辑架构。分层是职责和依赖方向约束，不要求为每层单独建立库或进程。

| 层 | 职责 | 建议物理位置 |
|---|---|---|
| UI Layer | Qt 窗口、用户交互、图像和结果呈现；将用户动作转为用例请求 | `src/ui/` |
| Application Layer | 用例编排、任务生命周期协调、调用领域规则和端口；向 UI 提供结果/状态 | `src/application/` |
| Domain Layer | `Image`、`InspectionTask`、`InspectionResult`、`Defect` 等业务概念和稳定规则；任务状态与检测结论分别建模 | `src/domain/` |
| Infrastructure Layer | SQLite/文件系统/日志实现、检测引擎实现、Qt 或系统 API 适配 | `src/infrastructure/` |

这是逻辑分层。首版按模块组织文件即可，不拆分成大量空类、空接口或独立组件。`resources/` 存放 Qt 资源等静态文件；`tests/` 存放轻量测试；`third_party/` 仅作为受控依赖目录占位，当前不放入依赖。

## 2. 模块依赖关系

### 2.1 允许的依赖方向

依赖总体指向稳定的领域概念和应用定义的抽象：

```text
UI -> Application -> Domain
Infrastructure -> Application 抽象 / Domain
```

- UI 调用 Application 用例，不直接构造 SQL、操作数据库或运行算法实现。
- Application 编排领域对象；必要的仓储和检测引擎抽象由 Application 层定义，具体实现由 Infrastructure 层提供。实现代码可按职责放在 `src/infrastructure/`，抽象的逻辑位置为 `src/application/`（例如后续建立 `ports/` 子目录）。
- Domain 只包含稳定业务概念和规则，不依赖 Qt/Qt Widgets、SQLite、OpenCV 或 ONNX Runtime；Domain 类型不得暴露 `QImage`、`cv::Mat` 等框架/库类型。
- Infrastructure 实现外部 I/O 和算法适配，并依赖 Application 定义的抽象；应用启动时由 Composition Root 组装具体实现并注入用例。
- `Domain` 不应反向依赖 `Application`、`UI` 或 `Infrastructure`。`Application` 不应依赖具体基础设施实现。

为避免 UI 与业务逻辑耦合，UI 只负责展示和收集输入；任务状态转换、校验、持久化顺序和错误映射归 Application/Domain。首版可以使用普通 C++ 类型及 Qt 信号/槽传递交互结果，但不得让界面控件成为领域状态来源。

### 2.2 模拟检测器的替换边界

Application 面向 `IInspectionEngine` 这样的检测能力抽象。V0.1 的模拟实现遵循同一输入/输出契约，并在结果中标示模拟性质；V0.2/V1.0 可分别增加 OpenCV 或 ONNX Runtime 实现。替换实现不应改变 UI 的调用方式或领域结果表达，差异由组合根选择具体实现。

这不是要求在首版实现插件系统或运行时动态加载。静态编译、启动时选择单一实现更简单，动态插件化是否需要 TBD。

### 2.3 Composition Root（应用组装入口）

Composition Root 是创建并连接应用各层具体对象的唯一启动位置，不是额外的业务层。V0.1 可放在 `src/main.cpp`：启动时创建文件/数据库仓储及模拟检测引擎等 Infrastructure 实现，将它们作为构造依赖传给 Application 用例，再将用例交给 UI 使用。具体构造顺序和初始化配置按实际实现确定。

Application 仅依赖抽象，不自行创建 SQLite 仓储、文件系统实现或模拟引擎；UI 不查找全局服务或自行实例化 Infrastructure 对象。Composition Root 负责对象生命周期和初始化失败反馈。后续切换检测引擎时，在该入口选择不同实现，不需让 UI 依赖新引擎类型。

## 3. 核心接口设计

接口仅在存在变化边界、隔离外部 I/O、或需要替换/测试实现时引入。下表中的仓储和检测引擎抽象已由 Application 层实现，具体实现位于 Infrastructure 层。

这些抽象的接口定义归 Application 层所有（`src/application/ports.h`）；Infrastructure 层提供实现（`src/infrastructure/`）。

| 抽象 | 职责 | 必要性与边界 |
|---|---|---|
| `IImageRepository` | 保存/读取图像元数据和应用内图像引用 | 隔离 SQLite 及应用数据目录的具体实现。V0.1 导入用例要求实现将源文件复制到应用管理目录、保存数据库相对路径和元数据；文件复制与数据库写入失败时的清理/错误语义须遵循需求验收标准。 |
| `IInspectionRepository` | 保存任务与结果，并按条件查询历史记录 | 让 Application 不依赖 SQLite 查询细节；可通过替代实现测试用例。任务和结果是否拆为两个接口，依据后续事务和查询需求决定，不预先拆分。 |
| `IInspectionEngine` | 执行一次检测，返回检测结论或明确失败；后续支持取消/进度时扩展契约 | 模拟算法与真实算法属于易变实现，稳定输入输出边界可隔离算法依赖并允许替换。任务状态与检测结论分开表达：执行异常是任务 `Failed`，不是检测结论 `Fail`；失败/取消不生成 `InspectionResult`，错误保存在任务记录中。 |
| `IImageProcessor` | 可选地执行有明确输入和输出的像素变换/处理 | V0.1 的缩放、适配视图和旋转仅是显示操作，不足以单独要求此抽象。只有当独立图像处理用例或 OpenCV 替换边界实际形成时，才在 Application 定义相应端口；不要为了接口而接口。 |

接口不应暴露 SQL、Qt 控件或厂商 SDK 类型。领域类型和图像数据的具体值语义、所有权、错误模型在首次实现前确认，避免用未验证的抽象过早固定 API。

### 3.1 SQLite 与配置决策

V0.1 选择 Qt SQL 的 QSQLITE 驱动，避免再引入单独的 SQLite 依赖；数据库位于应用数据目录。仓储实现通过事务保存已完成任务及结果。macOS 打包需将 Qt SQL 驱动插件一并部署。数据库模式升级、备份和恢复策略仍待后续设计。

V0.1 图像导入的持久化约定已经确定：原始文件复制到应用管理的数据目录；数据库只保存相对于该目录的路径，并保留原始文件名和必要元数据。复制失败不得留下成功导入记录或不完整文件；若后续数据库写入失败，应尽力清理已复制文件并明确报告错误，清理失败需留下诊断信息。文件系统与数据库无法天然组成单一原子事务，具体暂存、提交和补偿实现待落地时确定。

### 3.2 图像数据类型和所有权边界

Domain 层的 `Image` 只表达图像身份、应用内部相对路径及稳定元数据，不承载像素缓冲区，也不使用 `QImage`、`cv::Mat` 等类型。当前预览在 UI 层使用 Qt 图像类型；Infrastructure 用 `QImageReader` 校验图像元数据；检测引擎只接收 Domain 元数据，模拟实现不读取像素。Qt 和 OpenCV 类型不能传播到 Domain 或 Application 的公共契约。

真实图像处理或模型推理实施前，仍需确定 Application/适配边界使用何种中立图像数据表示，以及像素缓冲区的格式、通道顺序、步长、色彩空间和尺寸约束。内存数据由谁拥有、是否只读共享、跨线程如何保持生命周期、何时复制也待确认；适配器负责在库类型与选定的中立表示之间转换。V0.1 模拟缺陷框使用源图像像素坐标，原点在左上角。

## 4. 数据流设计

```mermaid
flowchart LR
    U[用户操作] --> UI[UI Layer<br/>Qt 界面]
    UI --> APP[Application Layer<br/>用例与任务编排]
    APP --> DOM[Domain Layer<br/>实体与规则]
    APP --> PORTS[Application 定义的抽象]
    CR[Composition Root<br/>创建并注入实现] -.-> PORTS
    CR -.-> INFRA[Infrastructure 实现<br/>SQLite / 文件系统 / 日志 / 检测引擎]
    PORTS -.运行时调用.-> INFRA
    INFRA -.结果/错误.-> APP
    APP --> UI
```

### 4.1 主用例数据流

1. UI 将导入、创建任务、查看历史等操作转换为 Application 用例请求。
2. 导入用例验证输入；Infrastructure 将图片复制到应用管理目录并保存相对路径和元数据。复制或持久化失败时返回明确错误，不伪装成成功导入。
3. Application 创建 `Pending` 任务，启动后转为 `Running`，并调用通过 Composition Root 注入的检测引擎抽象。
4. 检测执行成功时任务转为 `Completed`，并有独立的 `Pass`、`Fail` 或 `Unknown` 检测结论；执行失败/取消则为 `Failed`/`Cancelled`，不生成 `InspectionResult`，错误信息保留在任务记录中。
5. Application 调用仓储抽象保存任务/结果或查询历史；存储失败以明确错误返回。
6. 用例返回展示所需数据、任务状态和（仅成功完成时的）检测结论给 UI；UI 更新视图，不直接操作基础设施。

成功完成的任务与结果在一个 SQLite 事务中保存；任务状态转换和失败错误会单独持久化。图像文件先复制到临时文件、校验后改名，再写入数据库；数据库写入失败时清理已复制文件，清理失败会写日志。真实算法所需的图像像素数据加载方式仍待设计。

## 5. 并发设计

### 5.1 线程职责

- **UI 线程：** Qt 窗口、控件、模型/视图更新及用户交互；避免同步执行可能耗时的图像读取、处理或推理。
- **后台线程：** 未来的图像解码/处理和真实检测任务。V0.1 模拟执行由 Qt 定时器延迟后触发，检测计算本身不读取像素；当前不创建后台线程或线程池。
- **持久化：** 由 Application 协调；确认数据库连接线程归属和并发策略后，避免跨线程共享不安全连接。

Qt 对象及界面控件不得由后台线程直接读写。线程间通过 queued signal/slot、任务结果对象或明确的 Qt 任务机制传递状态和结果；接收端在 UI 线程更新控件。

### 5.2 状态、取消与异常

- 任务状态由应用用例作为权威状态来源，取值为 `Pending`、`Running`、`Completed`、`Failed`、`Cancelled`；UI 展示收到的状态/进度，不以控件状态替代业务状态。
- 检测结论与任务状态独立，取值为 `Pass`、`Fail`、`Unknown`。只有成功完成的任务可以有检测结论；任务执行失败不能伪装成 `Fail` 检测结论或成功结果，失败/取消任务不生成 `InspectionResult`。
- 后台执行发出开始、进度（若定义）、完成、失败或取消结果；消息顺序和任务标识需能关联到原任务。
- 取消通过协作式取消请求传递，由检测引擎在安全检查点响应；取消是否能中断底层算法及其粒度 TBD。
- 后台错误必须转换为明确失败结果并记录必要上下文；不能跨线程抛出未处理异常或静默吞掉错误。
- 首版不设计通用线程池、调度器或分布式队列。只有在实测或并发用例明确要求时再扩展。

## 6. 工程目录与 CMake 方案

建议初始目录：

```text
IndustrialVision/
├── CMakeLists.txt
├── README.md
├── .gitignore
├── docs/
│   ├── requirements.md
│   └── architecture.md
├── src/
│   ├── main.cpp
│   ├── ui/
│   ├── application/
│   ├── domain/
│   └── infrastructure/
├── resources/
├── tests/
└── third_party/
```

职责解释：

- 根 `CMakeLists.txt` 定义 C++17 工程、核心库、基础设施库、应用目标和测试目标；默认构建 Qt 应用，需要 Qt 6 Core、Gui、Sql、Widgets。
- `src/main.cpp` 是 Composition Root，创建 SQLite 仓储、模拟检测引擎、Application 用例和主窗口。
- `src/` 按逻辑职责分层，初始子目录仅放 `.gitkeep`，不预建空类型。
- `docs/` 存放需求与架构的主文档。
- `resources/` 用于未来图标、翻译、Qt 资源清单等，不提前添加资源处理工具。
- `tests/` 存放基于 CTest 的轻量验证程序；不添加第三方测试框架。
- `third_party/` 仅为未来经审查的依赖管理留位；不提交或下载第三方源码。

CMake 通过 `find_package(Qt6 REQUIRED COMPONENTS Core Gui Sql Widgets)` 查找依赖，并按目标链接。CTest 使用仓库自带的轻量测试程序，不引入第三方测试框架。macOS 的 `package_macos` 目标调用 `macdeployqt` 将 Qt 框架和插件部署到 `.app` 包并生成 `.dmg`；Windows 打包需在 Windows 构建环境验证。当前不加入 OpenCV 或 ONNX Runtime。

## 7. 架构风险和待确认事项

- V0.1 已选择 Qt SQL/QSQLITE；数据库后续迁移、备份和记录保留策略尚未确定。
- 应用数据目录由 `QStandardPaths::AppLocalDataLocation` 决定；平台实际路径、迁移/备份策略和用户删除图片后的记录处理规则待确认。图片复制失败及数据库写入后的补偿逻辑已在 V0.1 实现。
- 图像格式、坐标约定、跨层中立图像表示、像素数据所有权/生命周期/线程安全和大图像内存策略待样本验证；Domain 不依赖 Qt 或 OpenCV 图像类型。
- V0.1 模拟任务通过 Qt 定时器体现运行状态并支持取消；真实检测任务是否需要后台异步、进度及更细粒度取消，待实际算法验证。
- macOS/Windows 最低系统、编译器、Qt 版本、CI 和分发方式 TBD。
- 检测指标、模型管理、工业相机/PLC 接入均需独立需求，不在架构中预置具体实现。

## 8. V0.1 实现边界

当前实现包括本地 PNG/JPEG/BMP 导入与应用目录复制、预览及显示变换、任务创建/模拟执行/取消、模拟结果展示、SQLite 持久化和历史查询。模拟结果根据文件名演示，不检查图像像素，不使用真实标注 dataset，也不可用于生产判定。OpenCV、ONNX Runtime、相机 SDK、PLC、模型训练、权限系统和复杂线程框架仍未实现。
