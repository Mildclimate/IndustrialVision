#include "application/inspection_service.h"
#include "infrastructure/file_logger.h"
#include "infrastructure/otsu_inspection_engine.h"
#include "infrastructure/qt_image_source.h"
#include "infrastructure/sqlite_repository.h"
#include "ui/main_window.h"

#include <QApplication>
#include <QMessageBox>
#include <QStandardPaths>

#include <exception>

int main(int argc, char* argv[])
{
    // Initialize the Qt application
    QApplication application(argc, argv);

    QCoreApplication::setOrganizationName(QStringLiteral("IndustrialVision")); // 组织或者厂商或者公司名字
    QCoreApplication::setApplicationName(QStringLiteral("工厂视觉检测")); // 应用程序的名字
    // app 数据存储位置 常量固定
    const QString dataDirectory = QStandardPaths::writableLocation(
        // 当前应用的本地数据目录
        QStandardPaths::AppLocalDataLocation);

    try {
        // 图片资源 日志等放入
        industrial_vision::infrastructure::initializeFileLogging(dataDirectory);
        // 用例任务流程产出的数据放入sqllite数据库中
        industrial_vision::infrastructure::SqliteRepository repository(dataDirectory);
        // 把托管目录里的图片解码成中立像素数据，供真实算法读取
        industrial_vision::infrastructure::QtImageSource imageSource(
            repository, dataDirectory);
        industrial_vision::infrastructure::OtsuInspectionEngine engine;
        industrial_vision::application::InspectionService inspectionService(
            repository, repository, imageSource, engine);
        industrial_vision::ui::MainWindow window(inspectionService, repository);\
        // Show the main window
        window.show();
        // Start the Qt event loop
        return application.exec();
    } catch (const std::exception& error) {
        qCritical() << "Application startup failed:" << error.what();
        QMessageBox::critical(
            nullptr,
            QStringLiteral("IndustrialVision 启动失败"),
            QString::fromUtf8(error.what()));
        return 1;
    }
}
