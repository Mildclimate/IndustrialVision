#pragma once

#include "application/inspection_service.h"
#include "infrastructure/sqlite_repository.h"

#include <QImage>
#include <QMainWindow>

#include <memory>
#include <thread>

class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QTableWidget;
class QTimer;

namespace industrial_vision::ui {
// MainWindow 公开继承 final 不允许其他类再继承MainWindow
class MainWindow final : public QMainWindow {
public:
    // 构造函数
    MainWindow(
        application::InspectionService& inspectionService,
        infrastructure::SqliteRepository& repository);
    ~MainWindow() override;

private:
    void buildInterface();
    void importImage();
    void refreshImages();
    void refreshHistory(const QString& preferredTaskId = {});
    void selectImage(const QString& imageId);
    void createTask();
    void startSelectedTask();
    void cancelActiveTask();
    void startInspectionWorker();
    void handleInspectionSucceeded(domain::InspectionResult result);
    void handleInspectionAborted(domain::TaskStatus status, const QString& message);
    void showSelectedRecord();
    void showError(const QString& title, const std::exception& error);
    QString selectedImageId() const;
    QString selectedTaskId() const;
    void fitImageToView();

    application::InspectionService& inspectionService_;
    infrastructure::SqliteRepository& repository_;

    QListWidget* imageList_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QGraphicsView* imageView_ = nullptr;
    QLabel* imageStatus_ = nullptr;
    QPlainTextEdit* resultDetails_ = nullptr;
    QTableWidget* historyTable_ = nullptr;

    QImage currentImage_;
    QString activeTaskId_;
    // 检测算法在后台线程跑；像素和任务快照通过共享所有权跨线程传递。
    std::shared_ptr<application::PreparedInspection> activePrepared_;
    std::thread worker_;
    int currentRotation_ = 0;
};

} // namespace industrial_vision::ui
