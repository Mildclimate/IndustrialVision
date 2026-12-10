#include "application/inspection_service.h"
#include "domain/entities.h"
#include "infrastructure/otsu_inspection_engine.h"
#include "infrastructure/qt_image_source.h"
#include "infrastructure/simulated_inspection_engine.h"
#include "infrastructure/sqlite_repository.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

void require(bool condition, const std::string& message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class FailingEngine final : public industrial_vision::application::IInspectionEngine {
public:
    std::string id() const override
    {
        return "failing-test-engine";
    }

    industrial_vision::domain::InspectionResult inspect(
        const industrial_vision::domain::Image&,
        const industrial_vision::application::ImageFrame&,
        const industrial_vision::application::CancelToken&) override
    {
        throw std::runtime_error("simulated engine failure");
    }
};

// 模拟一个真正耗时的算法：只有轮询到取消请求才退出。
class SlowEngine final : public industrial_vision::application::IInspectionEngine {
public:
    std::string id() const override
    {
        return "slow-test-engine";
    }

    industrial_vision::domain::InspectionResult inspect(
        const industrial_vision::domain::Image&,
        const industrial_vision::application::ImageFrame&,
        const industrial_vision::application::CancelToken& token) override
    {
        for (int step = 0; step < 200; ++step) {
            if (token.isCancelled()) {
                throw industrial_vision::application::InspectionCancelled{};
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        industrial_vision::domain::InspectionResult result;
        result.conclusion = industrial_vision::domain::InspectionConclusion::Pass;
        return result;
    }
};

void testDomainConversions()
{
    using namespace industrial_vision::domain;
    require(taskStatusFromString(toString(TaskStatus::Cancelled))
                == TaskStatus::Cancelled,
            "Task status conversion should round-trip.");
    require(conclusionFromString(toString(InspectionConclusion::Unknown))
                == InspectionConclusion::Unknown,
            "Conclusion conversion should round-trip.");

    bool rejectedInvalidStatus = false;
    try {
        taskStatusFromString("Success");
    } catch (const std::invalid_argument&) {
        rejectedInvalidStatus = true;
    }
    require(rejectedInvalidStatus, "Unknown task states must be rejected.");
}

void testImportAndInspectionPersistence(const QString& temporaryRoot)
{
    using namespace industrial_vision;
    const QString sourcePath = QDir(temporaryRoot).filePath(
        QStringLiteral("metal-0.png"));

    QImage sourceImage(96, 72, QImage::Format_RGB32);
    sourceImage.fill(QColor(160, 170, 180));
    require(sourceImage.save(sourcePath, "PNG"),
            "Test image should be written.");

    const QString dataDirectory = QDir(temporaryRoot).filePath("app-data");
    std::string completedTaskId;
    std::string failedTaskId;
    std::string cancelledTaskId;
    std::string runningCancelledTaskId;
    std::string imageId;

    {
        infrastructure::SqliteRepository repository(dataDirectory);
        infrastructure::QtImageSource imageSource(repository, dataDirectory);
        infrastructure::SimulatedInspectionEngine simulatedEngine;
        application::InspectionService service(
            repository, repository, imageSource, simulatedEngine);

        const QByteArray sourceBytes = sourcePath.toUtf8();
        const auto image = service.importImage(std::string(
            sourceBytes.constData(), static_cast<std::size_t>(sourceBytes.size())));
        imageId = image.id;
        require(image.relativePath.rfind("images/", 0) == 0,
                "Database image path should be relative to the data directory.");
        require(image.originalFileName == "metal-0.png",
                "Original image filename should be preserved.");
        require(image.width == 96 && image.height == 72,
                "Image dimensions should be stored.");
        require(QFileInfo(repository.absoluteImagePath(image)).exists(),
                "Image bytes should be copied into managed storage.");

        const QString invalidPath = QDir(temporaryRoot).filePath("not-an-image.txt");
        QFile invalidFile(invalidPath);
        require(invalidFile.open(QIODevice::WriteOnly), "Test invalid file should open.");
        invalidFile.write("not image data");
        invalidFile.close();
        bool rejectedUnsupported = false;
        try {
            const QByteArray invalidBytes = invalidPath.toUtf8();
            repository.importImage(std::string(
                invalidBytes.constData(),
                static_cast<std::size_t>(invalidBytes.size())));
        } catch (const std::exception&) {
            rejectedUnsupported = true;
        }
        require(rejectedUnsupported, "Unsupported input should be rejected.");
        require(repository.listImages().size() == 1,
                "Rejected input must not create an image record.");

        const QString corruptPath = QDir(temporaryRoot).filePath("corrupt.png");
        QFile corruptFile(corruptPath);
        require(corruptFile.open(QIODevice::WriteOnly),
                "Corrupt image fixture should open.");
        corruptFile.write("not a PNG image");
        corruptFile.close();
        bool rejectedCorruptImage = false;
        try {
            const QByteArray corruptBytes = corruptPath.toUtf8();
            repository.importImage(std::string(
                corruptBytes.constData(),
                static_cast<std::size_t>(corruptBytes.size())));
        } catch (const std::exception&) {
            rejectedCorruptImage = true;
        }
        require(rejectedCorruptImage,
                "Corrupt supported-format image should be rejected.");
        require(repository.listImages().size() == 1,
                "Corrupt input must not create an image record.");
        require(QDir(QDir(dataDirectory).filePath("images"))
                    .entryList({QStringLiteral("*.part")}, QDir::Files)
                    .isEmpty(),
                "Failed image validation should clean its staged copy.");

        const auto task = service.createTask(image.id);
        require(task.status == domain::TaskStatus::Pending,
                "New task should start Pending.");
        auto runningTask = service.startTask(task.id);
        require(runningTask.status == domain::TaskStatus::Running,
                "Started task should be Running.");
        const auto outcome = service.completeTask(task.id);
        require(outcome.succeeded
                    && outcome.task.status == domain::TaskStatus::Completed,
                "Simulation should complete successfully.");
        completedTaskId = task.id;

        const auto completedRecord = repository.findRecord(task.id);
        require(completedRecord && completedRecord->result,
                "Completed task should persist a result.");
        require(completedRecord->result->isSimulated,
                "Simulated result must be explicitly identified.");
        require(completedRecord->result->conclusion
                    == domain::InspectionConclusion::Fail
                    && completedRecord->result->defects.size() == 1,
                "The known synthetic sample should include an illustrative defect.");
        const auto& defect = completedRecord->result->defects.front();
        require(!defect.id.empty()
                    && defect.x >= 0 && defect.y >= 0
                    && defect.x + defect.width <= image.width
                    && defect.y + defect.height <= image.height,
                "Synthetic defect should have a unique ID and valid pixel bounds.");
        require(completedRecord->result->conclusion
                    == domain::InspectionConclusion::Pass
                || completedRecord->result->conclusion
                    == domain::InspectionConclusion::Fail
                || completedRecord->result->conclusion
                    == domain::InspectionConclusion::Unknown,
                "Simulation should use a valid inspection conclusion.");

        FailingEngine failingEngine;
        application::InspectionService failingService(
            repository, repository, imageSource, failingEngine);
        const auto failedTask = failingService.createTask(image.id);
        failingService.startTask(failedTask.id);
        const auto failedOutcome = failingService.completeTask(failedTask.id);
        require(!failedOutcome.succeeded
                    && failedOutcome.task.status == domain::TaskStatus::Failed,
                "Engine failure should mark the task Failed.");
        const auto failedRecord = repository.findRecord(failedTask.id);
        require(failedRecord && !failedRecord->result,
                "Failed task must not create a fabricated result.");
        failedTaskId = failedTask.id;

        const auto pendingTask = service.createTask(image.id);
        const auto cancelledTask = service.cancelTask(pendingTask.id);
        require(cancelledTask.status == domain::TaskStatus::Cancelled,
                "Pending task should be cancellable.");
        const auto cancelledRecord = repository.findRecord(pendingTask.id);
        require(cancelledRecord && !cancelledRecord->result,
                "Cancelled task must not create a result.");
        cancelledTaskId = pendingTask.id;

        const auto repeatedTask = service.createTask(image.id);
        service.startTask(repeatedTask.id);
        const auto repeatedOutcome = service.completeTask(repeatedTask.id);
        require(repeatedOutcome.succeeded,
                "A second inspection of the same image should also complete.");
        const auto repeatedRecord = repository.findRecord(repeatedTask.id);
        require(repeatedRecord && repeatedRecord->result
                    && !repeatedRecord->result->defects.empty()
                    && repeatedRecord->result->defects.front().id
                        != completedRecord->result->defects.front().id,
                "Repeated synthetic defects should receive unique database IDs.");

        const auto runningToCancel = service.createTask(image.id);
        service.startTask(runningToCancel.id);
        const auto runningCancelled = service.cancelTask(runningToCancel.id);
        require(runningCancelled.status == domain::TaskStatus::Cancelled,
                "Running task should be cancellable.");
        const auto runningCancelledRecord =
            repository.findRecord(runningToCancel.id);
        require(runningCancelledRecord && !runningCancelledRecord->result,
                "Cancelled running task must not create a result.");
        runningCancelledTaskId = runningToCancel.id;
    }

    {
        infrastructure::SqliteRepository repository(dataDirectory);
        require(repository.findImage(imageId).has_value(),
                "Image record should survive repository restart.");
        const auto completed = repository.findRecord(completedTaskId);
        const auto failed = repository.findRecord(failedTaskId);
        const auto cancelled = repository.findRecord(cancelledTaskId);
        const auto runningCancelled =
            repository.findRecord(runningCancelledTaskId);
        require(completed && completed->result,
                "Completed task and result should survive restart.");
        require(failed && failed->task.status == domain::TaskStatus::Failed
                    && !failed->result,
                "Failed task should persist without a result.");
        require(cancelled
                    && cancelled->task.status == domain::TaskStatus::Cancelled
                    && !cancelled->result,
                "Cancelled task should persist without a result.");
        require(runningCancelled
                    && runningCancelled->task.status == domain::TaskStatus::Cancelled
                    && !runningCancelled->result,
                "Cancelled running task should persist without a result.");
    }
}

void testLegacyDefectSchemaMigration(const QString& temporaryRoot)
{
    using namespace industrial_vision;
    const QString dataDirectory = QDir(temporaryRoot).filePath("legacy-data");
    require(QDir().mkpath(dataDirectory),
            "Legacy database directory should be created.");
    const QString databasePath = QDir(dataDirectory).filePath(
        QStringLiteral("industrialvision.sqlite"));
    const QString connectionName = QStringLiteral("legacy-schema-test");
    {
        QSqlDatabase database =
            QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
        database.setDatabaseName(databasePath);
        require(database.open(), "Legacy database should open.");
        QSqlQuery query(database);
        require(query.exec(
                    "CREATE TABLE defects (defect_id TEXT PRIMARY KEY, "
                    "result_id TEXT NOT NULL, type TEXT NOT NULL, x INTEGER NOT NULL, "
                    "y INTEGER NOT NULL, width INTEGER NOT NULL, height INTEGER NOT NULL, "
                    "confidence REAL NOT NULL, description TEXT NOT NULL)"),
                "Legacy defect table should be created.");
        database.close();
        database = QSqlDatabase();
    }
    QSqlDatabase::removeDatabase(connectionName);

    const QString sourcePath = QDir(temporaryRoot).filePath("metal-0.png");
    {
        infrastructure::SqliteRepository repository(dataDirectory);
        infrastructure::QtImageSource imageSource(repository, dataDirectory);
        infrastructure::SimulatedInspectionEngine engine;
        application::InspectionService service(
            repository, repository, imageSource, engine);
        const QByteArray sourceBytes = sourcePath.toUtf8();
        const auto image = service.importImage(std::string(
            sourceBytes.constData(), static_cast<std::size_t>(sourceBytes.size())));
        const auto task = service.createTask(image.id);
        service.startTask(task.id);
        const auto outcome = service.completeTask(task.id);
        require(outcome.succeeded, "Inspection should work after schema migration.");
        const auto record = repository.findRecord(task.id);
        require(record && record->result && record->result->defects.size() == 1,
                "Migrated schema should store defects without legacy confidence data.");
    }
}

void testOtsuEngineReadsPixels(const QString& temporaryRoot)
{
    using namespace industrial_vision;
    const QString dataDirectory = QDir(temporaryRoot).filePath("otsu-data");
    const QString sourcePath = QDir(temporaryRoot).filePath("otsu-case.png");

    QImage sourceImage(120, 90, QImage::Format_RGB32);
    sourceImage.fill(QColor(220, 220, 220));
    {
        QPainter painter(&sourceImage);
        painter.fillRect(QRect(40, 30, 24, 18), QColor(20, 20, 20));
    }
    require(sourceImage.save(sourcePath, "PNG"),
            "Otsu fixture image should be written.");

    infrastructure::SqliteRepository repository(dataDirectory);
    infrastructure::QtImageSource imageSource(repository, dataDirectory);
    infrastructure::OtsuInspectionEngine engine;
    application::InspectionService service(
        repository, repository, imageSource, engine);

    const QByteArray sourceBytes = sourcePath.toUtf8();
    const auto image = service.importImage(std::string(
        sourceBytes.constData(), static_cast<std::size_t>(sourceBytes.size())));

    const auto frame = imageSource.load(image.id);
    require(frame && frame->width == 120 && frame->height == 90,
            "Decoded frame should match the stored image dimensions.");
    require(frame->channels == 3 && frame->stride >= frame->width * 3,
            "Decoded frame should expose channel count and row stride.");

    const auto task = service.createTask(image.id);
    service.startTask(task.id);
    const auto outcome = service.completeTask(task.id);
    require(outcome.succeeded
                && outcome.task.status == domain::TaskStatus::Completed,
            "Otsu inspection should complete on a synthetic image.");

    const auto record = repository.findRecord(task.id);
    require(record && record->result, "Otsu inspection should persist a result.");
    require(!record->result->isSimulated,
            "The pixel-based engine must not label its result as simulated.");
    require(record->result->engineId == engine.id(),
            "Result should record which engine produced it.");
    require(record->result->conclusion == domain::InspectionConclusion::Fail,
            "A dark rectangle should be reported as a failing region.");
    require(record->result->defects.size() == 1,
            "The synthetic image contains exactly one dark region.");

    const auto& defect = record->result->defects.front();
    require(defect.x <= 40 && defect.y <= 30
                && defect.x + defect.width >= 64
                && defect.y + defect.height >= 48,
            "Detected region should cover the painted rectangle.");

    const auto repeatedTask = service.createTask(image.id);
    service.startTask(repeatedTask.id);
    require(service.completeTask(repeatedTask.id).succeeded,
            "Repeated Otsu inspection should also complete.");
    const auto repeatedRecord = repository.findRecord(repeatedTask.id);
    require(repeatedRecord && repeatedRecord->result
                && repeatedRecord->result->defects.size() == 1
                && repeatedRecord->result->defects.front().x == defect.x
                && repeatedRecord->result->defects.front().y == defect.y,
            "Repeated inspection of one image should be deterministic.");

    const QString uniformPath = QDir(temporaryRoot).filePath("otsu-uniform.png");
    QImage uniformImage(60, 60, QImage::Format_RGB32);
    uniformImage.fill(QColor(180, 180, 180));
    require(uniformImage.save(uniformPath, "PNG"),
            "Uniform fixture image should be written.");

    const QByteArray uniformBytes = uniformPath.toUtf8();
    const auto uniformImageRecord = service.importImage(std::string(
        uniformBytes.constData(), static_cast<std::size_t>(uniformBytes.size())));
    const auto uniformTask = service.createTask(uniformImageRecord.id);
    service.startTask(uniformTask.id);
    require(service.completeTask(uniformTask.id).succeeded,
            "A uniform image should still complete without throwing.");
    const auto uniformRecord = repository.findRecord(uniformTask.id);
    require(uniformRecord && uniformRecord->result
                && uniformRecord->result->conclusion
                    == domain::InspectionConclusion::Pass
                && uniformRecord->result->defects.empty(),
            "A flat image without contrast should pass with no defects.");
}

void testCancellationInterruptsRunningInspection(const QString& temporaryRoot)
{
    using namespace industrial_vision;
    const QString dataDirectory = QDir(temporaryRoot).filePath("cancel-data");
    const QString sourcePath = QDir(temporaryRoot).filePath("cancel-case.png");

    QImage sourceImage(48, 48, QImage::Format_RGB32);
    sourceImage.fill(QColor(200, 200, 200));
    require(sourceImage.save(sourcePath, "PNG"),
            "Cancellation fixture image should be written.");

    infrastructure::SqliteRepository repository(dataDirectory);
    infrastructure::QtImageSource imageSource(repository, dataDirectory);
    SlowEngine engine;
    application::InspectionService service(
        repository, repository, imageSource, engine);

    const QByteArray sourceBytes = sourcePath.toUtf8();
    const auto image = service.importImage(std::string(
        sourceBytes.constData(), static_cast<std::size_t>(sourceBytes.size())));
    const auto task = service.createTask(image.id);
    service.startTask(task.id);

    const auto prepared = service.prepareInspection(task.id);

    bool observedCancellation = false;
    std::thread worker([&service, &prepared, &observedCancellation] {
        try {
            service.runInspection(prepared);
        } catch (const application::InspectionCancelled&) {
            observedCancellation = true;
        }
    });

    // 等算法真正进入循环，再发出取消请求。
    std::this_thread::sleep_for(std::chrono::milliseconds(40));

    const auto pendingCancel = service.cancelTask(task.id);
    require(pendingCancel.status == domain::TaskStatus::Running,
            "Cancelling an in-flight task must not write the final state from the caller.");

    worker.join();
    require(observedCancellation,
            "Engine should stop at a checkpoint after cancellation.");

    const auto outcome = service.abortPreparedInspection(
        prepared, domain::TaskStatus::Cancelled, {});
    require(outcome.cancelled
                && outcome.task.status == domain::TaskStatus::Cancelled,
            "Aborted inspection should be reported as cancelled.");

    const auto record = repository.findRecord(task.id);
    require(record && record->task.status == domain::TaskStatus::Cancelled
                && !record->result && record->task.errorMessage.empty(),
            "Cancelled task must persist without a result or error message.");
}

} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    try {
        testDomainConversions();
        QTemporaryDir temporaryDirectory;
        require(temporaryDirectory.isValid(),
                "A temporary directory should be available.");
        testImportAndInspectionPersistence(temporaryDirectory.path());
        testLegacyDefectSchemaMigration(temporaryDirectory.path());
        testOtsuEngineReadsPixels(temporaryDirectory.path());
        testCancellationInterruptsRunningInspection(temporaryDirectory.path());
        std::cout << "All IndustrialVision tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
