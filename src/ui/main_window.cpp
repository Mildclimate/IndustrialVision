#include "ui/main_window.h"

#include "domain/entities.h"

#include <QAction>
#include <QAbstractItemView>
#include <QColor>
#include <QDir>
#include <QDialog>
#include <QFileDialog>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHeaderView>
#include <QImageReader>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QToolBar>
#include <QTransform>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace industrial_vision::ui {
namespace {

QString fromUtf8(const std::string& value)
{
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QString conclusionText(
    const std::optional<domain::InspectionResult>& result)
{
    if (!result) {
        return QStringLiteral("—");
    }

    QString text = QString::fromStdString(domain::toString(result->conclusion));
    if (result->isSimulated) {
        text += QStringLiteral("（模拟）");
    }
    return text;
}

} // namespace

// 构造函数
MainWindow::MainWindow(
    application::InspectionService& inspectionService,
    infrastructure::SqliteRepository& repository)
    : inspectionService_(inspectionService),
      repository_(repository)
{
    setWindowTitle(QStringLiteral("IndustrialVision - 工业视觉检测"));
    resize(1280, 800);
    buildInterface();

    refreshImages();
    refreshHistory();
}

MainWindow::~MainWindow()
{
    // 后台线程持有 this 作为回调上下文，先 join 再让对象析构。
    if (worker_.joinable()) {
        worker_.join();
    }
}

/*
 * 构建用户界面
 */
void MainWindow::buildInterface()
{
    auto* toolbar = addToolBar(QStringLiteral("检测操作"));
    toolbar->setMovable(false);

    const auto addAction = [toolbar](const QString& text, auto callback) {
        QAction* action = toolbar->addAction(text);
        QObject::connect(action, &QAction::triggered, callback);
        return action;
    };

    addAction(QStringLiteral("导入图片"), [this] { importImage(); });
    toolbar->addSeparator();
    addAction(QStringLiteral("创建任务"), [this] { createTask(); });
    addAction(QStringLiteral("开始检测"), [this] { startSelectedTask(); });
    addAction(QStringLiteral("取消任务"), [this] { cancelActiveTask(); });
    toolbar->addSeparator();
    addAction(QStringLiteral("放大"), [this] { imageView_->scale(1.25, 1.25); });
    addAction(QStringLiteral("缩小"), [this] { imageView_->scale(0.8, 0.8); });
    addAction(QStringLiteral("适应窗口"), [this] { fitImageToView(); });
    addAction(QStringLiteral("旋转 90°"), [this] {
        if (currentImage_.isNull()) {
            return;
        }
        currentRotation_ = (currentRotation_ + 90) % 360; // 0 90 180 270
        const QImage rotated = currentImage_.transformed(
            QTransform().rotate(currentRotation_), Qt::SmoothTransformation);
        scene_->clear();
        scene_->addPixmap(QPixmap::fromImage(rotated));
        scene_->setSceneRect(scene_->itemsBoundingRect());
        fitImageToView();
    });
    toolbar->addSeparator();
    addAction(QStringLiteral("刷新历史"), [this] { refreshHistory(); });

    auto* centralWidget = new QWidget(this);
    auto* mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setContentsMargins(8, 8, 8, 8);

    auto* splitter = new QSplitter(Qt::Horizontal, centralWidget);
    imageList_ = new QListWidget(splitter);
    imageList_->setMinimumWidth(190);
    imageList_->setMaximumWidth(320);
    connect(imageList_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* current) {
                if (current) {
                    selectImage(current->data(Qt::UserRole).toString());
                }
            });

    auto* workspace = new QWidget(splitter);
    auto* workspaceLayout = new QVBoxLayout(workspace);
    workspaceLayout->setContentsMargins(0, 0, 0, 0);

    imageStatus_ = new QLabel(
        QStringLiteral("导入本地 PNG、JPEG 或 BMP 图片开始体验。"), workspace);
    workspaceLayout->addWidget(imageStatus_);

    scene_ = new QGraphicsScene(this);
    imageView_ = new QGraphicsView(scene_, workspace);
    imageView_->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    imageView_->setBackgroundBrush(QColor(35, 38, 42));
    imageView_->setDragMode(QGraphicsView::ScrollHandDrag);
    workspaceLayout->addWidget(imageView_, 3);

    auto* historyTitle = new QLabel(QStringLiteral("检测任务与历史记录"), workspace);
    workspaceLayout->addWidget(historyTitle);

    historyTable_ = new QTableWidget(0, 5, workspace);
    historyTable_->setHorizontalHeaderLabels(
        {QStringLiteral("任务"), QStringLiteral("图像"), QStringLiteral("任务状态"),
         QStringLiteral("检测结论"), QStringLiteral("创建时间")});
    historyTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    historyTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    historyTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    historyTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    historyTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    historyTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    historyTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    historyTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    historyTable_->verticalHeader()->setVisible(false);
    connect(historyTable_, &QTableWidget::itemSelectionChanged, this,
            [this] { showSelectedRecord(); });
    workspaceLayout->addWidget(historyTable_, 2);

    resultDetails_ = new QPlainTextEdit(workspace);
    resultDetails_->setReadOnly(true);
    resultDetails_->setMaximumHeight(120);
    resultDetails_->setPlaceholderText(
        QStringLiteral("选择历史记录查看结果。"));
    workspaceLayout->addWidget(resultDetails_);

    splitter->addWidget(imageList_);
    splitter->addWidget(workspace);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    mainLayout->addWidget(splitter);
    setCentralWidget(centralWidget);
    statusBar()->showMessage(
        QStringLiteral("检测结果由灰度阈值算法生成，不可用于生产质量判定。"));
}

void MainWindow::importImage()
{
    QFileDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("导入金属零件图片"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setNameFilter(QStringLiteral("图片文件 (*.png *.jpg *.jpeg *.bmp)"));
    dialog.setViewMode(QFileDialog::Detail);
    // Avoid native-panel activation issues while debugging on macOS.
    dialog.setOption(QFileDialog::DontUseNativeDialog);

    const QString picturesDirectory =
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (!picturesDirectory.isEmpty() && QDir(picturesDirectory).exists()) {
        dialog.setDirectory(picturesDirectory);
    }

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QString filePath = dialog.selectedFiles().value(0);
    if (filePath.isEmpty()) {
        return;
    }

    try {
        const QByteArray pathBytes = filePath.toUtf8();
        const domain::Image image =
            inspectionService_.importImage(std::string(pathBytes.constData(),
                                                       static_cast<std::size_t>(pathBytes.size())));
        refreshImages();
        for (int index = 0; index < imageList_->count(); ++index) {
            auto* item = imageList_->item(index);
            if (item->data(Qt::UserRole).toString() == fromUtf8(image.id)) {
                imageList_->setCurrentItem(item);
                break;
            }
        }
        statusBar()->showMessage(
            QStringLiteral("已导入并复制图片：%1").arg(fromUtf8(image.originalFileName)),
            5000);
    } catch (const std::exception& error) {
        showError(QStringLiteral("图片导入失败"), error);
    }
}

void MainWindow::refreshImages()
{
    const QString selectedId = selectedImageId(); // 记录之前选择了谁
    {
        // 符合RAII原则，确保信号在刷新完成后被正确处理
        const QSignalBlocker blocker(imageList_); // 屏蔽信号 防止刷新时触发信号 画面闪烁 额外I/O
        imageList_->clear();
        // 遍历repository_中的所有图片
        // 最新导入的排最前面 ORDER BY imported_at DESC
        // 只查一次库
        for (const domain::Image& image : repository_.listImages()) {
            auto* item = new QListWidgetItem(
                QStringLiteral("%1\n%2 × %3")
                    .arg(fromUtf8(image.originalFileName)) // 图片名称
                    .arg(image.width) // 图片宽度
                    .arg(image.height), // 图片高度
                imageList_); // 所有权的转移问题
            // item的不同槽位
            item->setData(Qt::UserRole, fromUtf8(image.id)); // 图片ID
            item->setToolTip(fromUtf8(image.originalFileName)); // 图片名称
            // 判断后 设置当前选中项
            if (fromUtf8(image.id) == selectedId) {
                imageList_->setCurrentItem(item);
            }
        }

        if (!imageList_->currentItem() && imageList_->count() > 0) {
            imageList_->setCurrentRow(0);
        }
    }

    if (imageList_->currentItem()) {
        selectImage(imageList_->currentItem()->data(Qt::UserRole).toString());
    }
}

void MainWindow::refreshHistory(const QString& preferredTaskId)
{
    const QString selectedId = preferredTaskId.isEmpty()
        ? selectedTaskId()
        : preferredTaskId;
    const QSignalBlocker blocker(historyTable_);
    historyTable_->setRowCount(0);

    const auto records = repository_.listRecords(); // 从数据库中获取所有记录 查表
    for (const domain::InspectionRecord& record : records) {
        const int row = historyTable_->rowCount(); // 看下是第几行
        historyTable_->insertRow(row); // 插入行

        auto* taskItem = new QTableWidgetItem(
            QString::fromStdString(record.task.id.substr(
                0, std::min<std::size_t>(8, record.task.id.size()))));
        taskItem->setData(Qt::UserRole, fromUtf8(record.task.id));
        historyTable_->setItem(row, 0, taskItem);

        const auto image = repository_.findImage(record.task.imageId);
        // 图片基本信息
        historyTable_->setItem(
            row, 1,
            new QTableWidgetItem(image ? fromUtf8(image->originalFileName)
                                       : QStringLiteral("图片记录不可用")));

        // 任务状态
        historyTable_->setItem(
            row, 2,
            new QTableWidgetItem(
                QString::fromStdString(domain::toString(record.task.status))));

        // 任务结果
        historyTable_->setItem(
            row, 3,
            new QTableWidgetItem(conclusionText(record.result)));
        // 任务创建时间
        historyTable_->setItem(
            row, 4,
            new QTableWidgetItem(fromUtf8(record.task.createdAt)));

        if (fromUtf8(record.task.id) == selectedId) {
            historyTable_->selectRow(row);
        }
    }

    if (historyTable_->rowCount() > 0 && !historyTable_->selectionModel()->hasSelection()) {
        historyTable_->selectRow(0);
    } else if (historyTable_->rowCount() == 0) {
        resultDetails_->clear();
    }
    showSelectedRecord();
}

void MainWindow::selectImage(const QString& imageId)
{
    const QByteArray imageIdBytes = imageId.toUtf8();
    const auto image = repository_.findImage(std::string(
        imageIdBytes.constData(), static_cast<std::size_t>(imageIdBytes.size())));
    if (!image) {
        return;
    }

    QImageReader reader(repository_.absoluteImagePath(*image));
    reader.setAutoTransform(true);
    currentImage_ = reader.read();
    if (currentImage_.isNull()) {
        scene_->clear();
        imageStatus_->setText(QStringLiteral("图片无法读取：%1").arg(reader.errorString()));
        statusBar()->showMessage(QStringLiteral("预览失败：%1").arg(reader.errorString()));
        return;
    }

    currentRotation_ = 0; // 重置旋转角度
    scene_->clear();
    scene_->addPixmap(QPixmap::fromImage(currentImage_));
    scene_->setSceneRect(scene_->itemsBoundingRect());
    imageStatus_->setText(
        QStringLiteral("%1 — %2 × %3 px")
            .arg(fromUtf8(image->originalFileName))
            .arg(image->width)
            .arg(image->height));
    fitImageToView();
}

void MainWindow::createTask()
{
    const QString imageId = selectedImageId();
    if (imageId.isEmpty()) {
        QMessageBox::information(
            this, QStringLiteral("尚未选择图片"),
            QStringLiteral("请先导入并选择一张图片。"));
        return;
    }

    try {
        const QByteArray idBytes = imageId.toUtf8();
        const auto task = inspectionService_.createTask(std::string(
            idBytes.constData(), static_cast<std::size_t>(idBytes.size())));
        refreshHistory(fromUtf8(task.id));
        statusBar()->showMessage(
            QStringLiteral("已创建 Pending 任务：%1")
                .arg(QString::fromStdString(task.id.substr(0, 8))),
            5000);
    } catch (const std::exception& error) {
        showError(QStringLiteral("创建任务失败"), error);
    }
}

void MainWindow::startSelectedTask()
{
    if (!activeTaskId_.isEmpty()) {
        QMessageBox::information(
            this, QStringLiteral("已有任务运行中"),
            QStringLiteral("请先等待当前检测完成或取消它。"));
        return;
    }

    const QString taskId = selectedTaskId();
    if (taskId.isEmpty()) {
        QMessageBox::information(
            this, QStringLiteral("尚未选择任务"),
            QStringLiteral("请先创建或选择一个 Pending 任务。"));
        return;
    }

    try {
        const QByteArray idBytes = taskId.toUtf8();
        const auto task = inspectionService_.startTask(std::string(
            idBytes.constData(), static_cast<std::size_t>(idBytes.size())));
        activeTaskId_ = fromUtf8(task.id);
        refreshHistory(activeTaskId_);
        statusBar()->showMessage(
            QStringLiteral("检测运行中；可随时取消。"));
        startInspectionWorker();
    } catch (const std::exception& error) {
        activePrepared_.reset();
        activeTaskId_.clear();
        refreshHistory();
        showError(QStringLiteral("无法开始检测"), error);
    }
}

void MainWindow::cancelActiveTask()
{
    if (activeTaskId_.isEmpty()) {
        QMessageBox::information(
            this, QStringLiteral("没有运行中的任务"),
            QStringLiteral("先选择 Pending 任务并开始检测。"));
        return;
    }

    const QString taskId = activeTaskId_;
    const QByteArray idBytes = taskId.toUtf8();
    try {
        const auto task = inspectionService_.cancelTask(std::string(
            idBytes.constData(), static_cast<std::size_t>(idBytes.size())));
        if (task.status == domain::TaskStatus::Cancelled) {
            // 没有执行中的算法：状态已经直接落库。
            activeTaskId_.clear();
            activePrepared_.reset();
            refreshHistory(taskId);
            statusBar()->showMessage(
                QStringLiteral("任务已取消，未生成检测结果。"), 5000);
        } else {
            // 算法正在后台运行，最终状态由执行方写入。
            statusBar()->showMessage(
                QStringLiteral("已请求取消，等待算法在检查点退出…"));
        }
    } catch (const std::exception&) {
        // 算法可能恰好完成，此时任务已经不可取消。
        refreshHistory(taskId);
        statusBar()->showMessage(QStringLiteral("任务已结束，无需取消。"), 5000);
    }
}

void MainWindow::startInspectionWorker()
{
    // 回收上一个线程，避免 joinable 的 std::thread 被析构。
    if (worker_.joinable()) {
        worker_.join();
    }
    if (activeTaskId_.isEmpty()) {
        return;
    }

    const QByteArray idBytes = activeTaskId_.toUtf8();
    const std::string taskId(
        idBytes.constData(), static_cast<std::size_t>(idBytes.size()));

    // 读库与解码留在界面线程：Qt 的数据库连接只能在创建它的线程里使用。
    activePrepared_ = std::make_shared<application::PreparedInspection>(
        inspectionService_.prepareInspection(taskId));
    const auto prepared = activePrepared_;

    worker_ = std::thread([this, prepared] {
        // 纯计算：不碰数据库，只轮询取消令牌。
        try {
            auto result = inspectionService_.runInspection(*prepared);
            QTimer::singleShot(0, this, [this, result] {
                handleInspectionSucceeded(result);
            });
        } catch (const application::InspectionCancelled&) {
            QTimer::singleShot(0, this, [this] {
                handleInspectionAborted(domain::TaskStatus::Cancelled, QString());
            });
        } catch (const std::exception& error) {
            const QString message = fromUtf8(error.what());
            QTimer::singleShot(0, this, [this, message] {
                handleInspectionAborted(domain::TaskStatus::Failed, message);
            });
        }
    });
}

void MainWindow::handleInspectionSucceeded(domain::InspectionResult result)
{
    if (!activePrepared_) {
        return;
    }
    const QString taskId = fromUtf8(activePrepared_->task.id);
    try {
        inspectionService_.completePreparedInspection(
            *activePrepared_, std::move(result));
        statusBar()->showMessage(QStringLiteral("检测完成。"), 7000);
    } catch (const std::exception& error) {
        showError(QStringLiteral("检测结果保存失败"), error);
    }

    activePrepared_.reset();
    activeTaskId_.clear();
    refreshHistory(taskId);
}

void MainWindow::handleInspectionAborted(
    domain::TaskStatus status, const QString& message)
{
    if (!activePrepared_) {
        return;
    }
    const QString taskId = fromUtf8(activePrepared_->task.id);
    try {
        const auto outcome = inspectionService_.abortPreparedInspection(
            *activePrepared_, status, message.toStdString());
        if (outcome.cancelled) {
            statusBar()->showMessage(
                QStringLiteral("任务已取消，未生成检测结果。"), 5000);
        } else {
            statusBar()->showMessage(
                QStringLiteral("检测任务失败：%1")
                    .arg(fromUtf8(outcome.errorMessage)),
                7000);
        }
    } catch (const std::exception& error) {
        showError(QStringLiteral("更新任务状态失败"), error);
    }

    activePrepared_.reset();
    activeTaskId_.clear();
    refreshHistory(taskId);
}

void MainWindow::showSelectedRecord()
{
    const QString taskId = selectedTaskId();
    if (taskId.isEmpty()) {
        return;
    }

    const QByteArray idBytes = taskId.toUtf8();
    // 从数据库中获取任务记录 查表
    const auto record = repository_.findRecord(std::string(
        idBytes.constData(), static_cast<std::size_t>(idBytes.size())));
    if (!record) {
        resultDetails_->setPlainText(QStringLiteral("任务记录不存在。"));
        return;
    }
    // 从数据库中获取图片记录 查表
    const auto image = repository_.findImage(record->task.imageId);
    if (image) {
        const QString taskImageId = fromUtf8(image->id);
        for (int index = 0; index < imageList_->count(); ++index) {
            QListWidgetItem* item = imageList_->item(index);
            if (item->data(Qt::UserRole).toString() == taskImageId
                && imageList_->currentItem() != item) {
                imageList_->setCurrentItem(item);
                break;
            }
        }
    }
    // 编译时期作为常量转变 .arg是运行时计算
    QString details = QStringLiteral("任务状态：%1\n任务 ID：%2")
        .arg(QString::fromStdString(domain::toString(record->task.status)))
        .arg(fromUtf8(record->task.id));
    if (!record->task.errorMessage.empty()) {
        details += QStringLiteral("\n错误：%1").arg(fromUtf8(record->task.errorMessage));
    }
    if (record->result) {
        details += QStringLiteral("\n检测结论：%1\n%2")
            .arg(QString::fromStdString(
                domain::toString(record->result->conclusion)))
            .arg(fromUtf8(record->result->summary));
        for (const domain::Defect& defect : record->result->defects) {
            details += QStringLiteral("\n%1：x=%2, y=%3, w=%4, h=%5")
                .arg(fromUtf8(defect.type))
                .arg(defect.x)
                .arg(defect.y)
                .arg(defect.width)
                .arg(defect.height);
        }
        if (record->result->defects.empty()) {
            details += QStringLiteral("\n无缺陷明细。");
        }
    } else if (record->task.status == domain::TaskStatus::Failed
               || record->task.status == domain::TaskStatus::Cancelled) {
        details += QStringLiteral("\n此任务没有生成检测结论或结果。");
    }
    resultDetails_->setPlainText(details);
}

void MainWindow::showError(const QString& title, const std::exception& error)
{
    const QString message = QString::fromUtf8(error.what());
    qCritical().noquote() << title << message;
    QMessageBox::critical(this, title, message);
}

QString MainWindow::selectedImageId() const
{
    const auto* item = imageList_->currentItem();
    return item ? item->data(Qt::UserRole).toString() : QString();
}

QString MainWindow::selectedTaskId() const
{
    const int row = historyTable_->currentRow();
    const auto* item = row >= 0 ? historyTable_->item(row, 0) : nullptr;
    return item ? item->data(Qt::UserRole).toString() : QString();
}

/*
 * @brief MainWindow::fitImageToView 缩放图片以适应视图
 * @details 确保图片在视图中完整显示，保持宽高比
*/
void MainWindow::fitImageToView()
{
    if (scene_->items().empty()) {
        return;
    }
    imageView_->resetTransform();
    imageView_->fitInView(scene_->itemsBoundingRect(), Qt::KeepAspectRatio);
}

} // namespace industrial_vision::ui
