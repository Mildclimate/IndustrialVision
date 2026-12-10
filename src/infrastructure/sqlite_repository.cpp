#include "infrastructure/sqlite_repository.h"

#include "domain/entities.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace industrial_vision::infrastructure {
namespace {

QString toQString(const std::string& value)
{
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

std::string toUtf8(const QString& value)
{
    const QByteArray bytes = value.toUtf8();
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

std::string timestampNow()
{
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &time);
#else
    gmtime_r(&time, &utc);
#endif

    std::ostringstream stream;
    stream << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return stream.str();
}

[[noreturn]] void throwSqlError(const QString& operation, const QSqlError& error)
{
    throw std::runtime_error(
        toUtf8(operation + QStringLiteral(": ") + error.text()));
}

QString taskStatus(const domain::InspectionTask& task)
{
    return QString::fromStdString(domain::toString(task.status));
}

void bindTask(QSqlQuery& query, const domain::InspectionTask& task)
{
    query.bindValue(":task_id", toQString(task.id));
    query.bindValue(":image_id", toQString(task.imageId));
    query.bindValue(":status", taskStatus(task));
    query.bindValue(":engine_id", toQString(task.engineId));
    query.bindValue(":created_at", toQString(task.createdAt));
    query.bindValue(":started_at", toQString(task.startedAt));
    query.bindValue(":finished_at", toQString(task.finishedAt));
    query.bindValue(":error_message", toQString(task.errorMessage));
}

domain::InspectionTask readTask(const QSqlQuery& query, int offset = 0)
{
    domain::InspectionTask task;
    task.id = toUtf8(query.value(offset + 0).toString());
    task.imageId = toUtf8(query.value(offset + 1).toString());
    task.status = domain::taskStatusFromString(
        toUtf8(query.value(offset + 2).toString()));
    task.engineId = toUtf8(query.value(offset + 3).toString());
    task.createdAt = toUtf8(query.value(offset + 4).toString());
    task.startedAt = toUtf8(query.value(offset + 5).toString());
    task.finishedAt = toUtf8(query.value(offset + 6).toString());
    task.errorMessage = toUtf8(query.value(offset + 7).toString());
    return task;
}

domain::Image readImage(const QSqlQuery& query)
{
    domain::Image image;
    image.id = toUtf8(query.value(0).toString());
    image.relativePath = toUtf8(query.value(1).toString());
    image.originalFileName = toUtf8(query.value(2).toString());
    image.format = toUtf8(query.value(3).toString());
    image.width = query.value(4).toInt();
    image.height = query.value(5).toInt();
    image.fileSize = query.value(6).toLongLong();
    image.importedAt = toUtf8(query.value(7).toString());
    return image;
}

domain::InspectionResult readResult(const QSqlQuery& query, int offset = 0)
{
    domain::InspectionResult result;
    result.id = toUtf8(query.value(offset + 0).toString());
    result.taskId = toUtf8(query.value(offset + 1).toString());
    result.conclusion = domain::conclusionFromString(
        toUtf8(query.value(offset + 2).toString()));
    result.engineId = toUtf8(query.value(offset + 3).toString());
    result.isSimulated = query.value(offset + 4).toBool();
    result.completedAt = toUtf8(query.value(offset + 5).toString());
    result.summary = toUtf8(query.value(offset + 6).toString());
    return result;
}

QString imageSelectColumns()
{
    return QStringLiteral(
        "image_id, relative_path, original_file_name, format, width, height, "
        "file_size, imported_at");
}

} // namespace

SqliteRepository::SqliteRepository(QString dataDirectory)
    : dataDirectory_(QDir(std::move(dataDirectory)).absolutePath()),
      connectionName_(QStringLiteral("industrialvision-%1")
                          .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)))
{
    if (!QDir().mkpath(dataDirectory_)) {
        throw std::runtime_error(
            toUtf8(QStringLiteral("Cannot create application data directory: ")
                   + dataDirectory_));
    }

    database_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
    database_.setDatabaseName(QDir(dataDirectory_).filePath(
        QStringLiteral("industrialvision.sqlite")));
    if (!database_.open()) {
        throwSqlError(QStringLiteral("Cannot open the application database"),
                      database_.lastError());
    }

    initializeSchema();
    recoverInterruptedTasks();
}

SqliteRepository::~SqliteRepository()
{
    database_.close();
    database_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName_);
}

void SqliteRepository::initializeSchema()
{
    QSqlQuery query(database_);
    const QStringList statements{
        QStringLiteral("PRAGMA foreign_keys = ON"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS images ("
            "image_id TEXT PRIMARY KEY, relative_path TEXT NOT NULL UNIQUE, "
            "original_file_name TEXT NOT NULL, format TEXT NOT NULL, "
            "width INTEGER NOT NULL, height INTEGER NOT NULL, "
            "file_size INTEGER NOT NULL, imported_at TEXT NOT NULL)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS inspection_tasks ("
            "task_id TEXT PRIMARY KEY, image_id TEXT NOT NULL, "
            "task_status TEXT NOT NULL, engine_id TEXT NOT NULL, "
            "created_at TEXT NOT NULL, started_at TEXT NOT NULL DEFAULT '', "
            "finished_at TEXT NOT NULL DEFAULT '', error_message TEXT NOT NULL DEFAULT '', "
            "FOREIGN KEY(image_id) REFERENCES images(image_id))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS inspection_results ("
            "result_id TEXT PRIMARY KEY, task_id TEXT NOT NULL UNIQUE, "
            "conclusion TEXT NOT NULL, engine_id TEXT NOT NULL, "
            "is_simulated INTEGER NOT NULL, completed_at TEXT NOT NULL, "
            "summary TEXT NOT NULL, "
            "FOREIGN KEY(task_id) REFERENCES inspection_tasks(task_id))"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS defects ("
            "defect_id TEXT PRIMARY KEY, result_id TEXT NOT NULL, "
            "type TEXT NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL, "
            "width INTEGER NOT NULL, height INTEGER NOT NULL, "
            "description TEXT NOT NULL, "
            "FOREIGN KEY(result_id) REFERENCES inspection_results(result_id) "
            "ON DELETE CASCADE)"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_tasks_created_at "
            "ON inspection_tasks(created_at DESC)")
    };

    for (const QString& statement : statements) {
        if (!query.exec(statement)) {
            throwSqlError(QStringLiteral("Cannot initialize the database schema"),
                          query.lastError());
        }
    }

    bool hasLegacyConfidenceColumn = false;
    {
        QSqlQuery columns(database_);
        if (!columns.exec(QStringLiteral("PRAGMA table_info(defects)"))) {
            throwSqlError(QStringLiteral("Cannot inspect the defect schema"),
                          columns.lastError());
        }
        while (columns.next()) {
            if (columns.value(1).toString() == QStringLiteral("confidence")) {
                hasLegacyConfidenceColumn = true;
            }
        }
    }

    if (hasLegacyConfidenceColumn) {
        if (!database_.transaction()) {
            throwSqlError(QStringLiteral("Cannot begin defect schema migration"),
                          database_.lastError());
        }
        try {
            const QStringList migrationStatements{
                QStringLiteral("ALTER TABLE defects RENAME TO defects_legacy"),
                QStringLiteral(
                    "CREATE TABLE defects ("
                    "defect_id TEXT PRIMARY KEY, result_id TEXT NOT NULL, "
                    "type TEXT NOT NULL, x INTEGER NOT NULL, y INTEGER NOT NULL, "
                    "width INTEGER NOT NULL, height INTEGER NOT NULL, "
                    "description TEXT NOT NULL, "
                    "FOREIGN KEY(result_id) REFERENCES inspection_results(result_id) "
                    "ON DELETE CASCADE)"),
                QStringLiteral(
                    "INSERT INTO defects "
                    "(defect_id, result_id, type, x, y, width, height, description) "
                    "SELECT defect_id, result_id, type, x, y, width, height, description "
                    "FROM defects_legacy"),
                QStringLiteral("DROP TABLE defects_legacy")
            };
            for (const QString& statement : migrationStatements) {
                if (!query.exec(statement)) {
                    throwSqlError(QStringLiteral("Cannot migrate defect schema"),
                                  query.lastError());
                }
            }
            if (!database_.commit()) {
                throwSqlError(QStringLiteral("Cannot commit defect schema migration"),
                              database_.lastError());
            }
        } catch (...) {
            database_.rollback();
            throw;
        }
    }

    if (!query.exec(QStringLiteral("PRAGMA user_version = 2"))) {
        throwSqlError(QStringLiteral("Cannot update database schema version"),
                      query.lastError());
    }
}

void SqliteRepository::recoverInterruptedTasks()
{
    QSqlQuery query(database_);
    query.prepare(
        "UPDATE inspection_tasks SET task_status = 'Failed', "
        "finished_at = :finished_at, "
        "error_message = 'Application closed while this task was running.' "
        "WHERE task_status = 'Running'");
    query.bindValue(":finished_at", QString::fromStdString(timestampNow()));
    if (!query.exec()) {
        throwSqlError(QStringLiteral("Cannot recover interrupted inspection tasks"),
                      query.lastError());
    }
}

domain::Image SqliteRepository::importImage(const std::string& sourcePath)
{
    const QString source = toQString(sourcePath);
    const QFileInfo sourceInfo(source);
    if (!sourceInfo.exists() || !sourceInfo.isFile()) {
        throw std::runtime_error("The selected file does not exist.");
    }

    const QString extension = sourceInfo.suffix().toLower();
    if (extension != QStringLiteral("png")
        && extension != QStringLiteral("jpg")
        && extension != QStringLiteral("jpeg")
        && extension != QStringLiteral("bmp")) {
        throw std::runtime_error(
            "Unsupported image format. Use PNG, JPEG, or BMP.");
    }

    const QString imagesDirectory = QDir(dataDirectory_).filePath(QStringLiteral("images"));
    if (!QDir().mkpath(imagesDirectory)) {
        throw std::runtime_error("Cannot create the managed image directory.");
    }

    const QString imageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString destinationName = imageId + QLatin1Char('.') + extension;
    const QString destinationPath = QDir(imagesDirectory).filePath(destinationName);
    const QString temporaryPath = destinationPath + QStringLiteral(".part");

    if (!QFile::copy(source, temporaryPath)) {
        if (QFile::exists(temporaryPath) && !QFile::remove(temporaryPath)) {
            qCritical().noquote() << "Failed to clean incomplete image copy:"
                                  << temporaryPath;
        }
        throw std::runtime_error(
            "Could not copy the selected image into the application data directory.");
    }

    QImageReader reader(temporaryPath);
    reader.setAutoTransform(true);
    const QImage decoded = reader.read();
    if (decoded.isNull()) {
        const QString decodeError = reader.errorString();
        if (!QFile::remove(temporaryPath)) {
            qCritical().noquote() << "Failed to clean invalid image copy:"
                                  << temporaryPath;
        }
        throw std::runtime_error(
            toUtf8(QStringLiteral("The selected file is not a readable image: ")
                   + decodeError));
    }

    if (!QFile::rename(temporaryPath, destinationPath)) {
        if (QFile::exists(temporaryPath) && !QFile::remove(temporaryPath)) {
            qCritical().noquote() << "Failed to clean staged image:"
                                  << temporaryPath;
        }
        throw std::runtime_error("Could not finalize the managed image copy.");
    }

    const QString relativePath = QStringLiteral("images/") + destinationName;
    const QByteArray formatBytes = reader.format().toLower();

    domain::Image image;
    image.id = toUtf8(imageId);
    image.relativePath = toUtf8(relativePath);
    image.originalFileName = toUtf8(sourceInfo.fileName());
    image.format = std::string(formatBytes.constData(),
                               static_cast<std::size_t>(formatBytes.size()));
    image.width = decoded.width();
    image.height = decoded.height();
    image.fileSize = QFileInfo(destinationPath).size();
    image.importedAt = timestampNow();

    try {
        if (!database_.transaction()) {
            throwSqlError(QStringLiteral("Cannot begin image import transaction"),
                          database_.lastError());
        }

        QSqlQuery query(database_);
        query.prepare(
            "INSERT INTO images "
            "(image_id, relative_path, original_file_name, format, width, height, "
            "file_size, imported_at) "
            "VALUES (:image_id, :relative_path, :original_file_name, :format, "
            ":width, :height, :file_size, :imported_at)");
        query.bindValue(":image_id", toQString(image.id));
        query.bindValue(":relative_path", toQString(image.relativePath));
        query.bindValue(":original_file_name", toQString(image.originalFileName));
        query.bindValue(":format", toQString(image.format));
        query.bindValue(":width", image.width);
        query.bindValue(":height", image.height);
        query.bindValue(":file_size", image.fileSize);
        query.bindValue(":imported_at", toQString(image.importedAt));
        if (!query.exec()) {
            throwSqlError(QStringLiteral("Cannot save image metadata"),
                          query.lastError());
        }
        if (!database_.commit()) {
            throwSqlError(QStringLiteral("Cannot commit image import"),
                          database_.lastError());
        }
    } catch (const std::exception& error) {
        database_.rollback();
        if (!QFile::remove(destinationPath)) {
            const QString cleanupError =
                QStringLiteral(" Failed to remove copied file: ") + destinationPath;
            qCritical().noquote() << error.what() << cleanupError;
            throw std::runtime_error(std::string(error.what()) + toUtf8(cleanupError));
        }
        throw;
    }

    return image;
}

std::optional<domain::Image> SqliteRepository::findImage(const std::string& imageId)
{
    QSqlQuery query(database_);
    query.prepare(QStringLiteral("SELECT ") + imageSelectColumns()
                  + QStringLiteral(" FROM images WHERE image_id = :image_id"));
    query.bindValue(":image_id", toQString(imageId));
    if (!query.exec()) {
        throwSqlError(QStringLiteral("Cannot find image"), query.lastError());
    }
    if (!query.next()) {
        return std::nullopt;
    }
    return readImage(query);
}

std::vector<domain::Image> SqliteRepository::listImages()
{
    QSqlQuery query(database_);
    if (!query.exec(QStringLiteral("SELECT ") + imageSelectColumns()
                    + QStringLiteral(" FROM images ORDER BY imported_at DESC"))) {
        throwSqlError(QStringLiteral("Cannot list imported images"), query.lastError());
    }

    std::vector<domain::Image> images;
    while (query.next()) {
        images.push_back(readImage(query));
    }
    return images;
}

void SqliteRepository::saveTask(const domain::InspectionTask& task)
{
    QSqlQuery query(database_);
    query.prepare(
        "INSERT INTO inspection_tasks "
        "(task_id, image_id, task_status, engine_id, created_at, started_at, "
        "finished_at, error_message) "
        "VALUES (:task_id, :image_id, :status, :engine_id, :created_at, "
        ":started_at, :finished_at, :error_message) "
        "ON CONFLICT(task_id) DO UPDATE SET "
        "task_status = excluded.task_status, engine_id = excluded.engine_id, "
        "started_at = excluded.started_at, finished_at = excluded.finished_at, "
        "error_message = excluded.error_message");
    bindTask(query, task);
    if (!query.exec()) {
        throwSqlError(QStringLiteral("Cannot save inspection task"), query.lastError());
    }
}

void SqliteRepository::saveCompletedInspection(
    const domain::InspectionTask& task,
    const domain::InspectionResult& result)
{
    if (task.status != domain::TaskStatus::Completed
        || result.taskId != task.id) {
        throw std::invalid_argument(
            "A completed task and its matching inspection result are required.");
    }
    if (!database_.transaction()) {
        throwSqlError(QStringLiteral("Cannot begin result transaction"),
                      database_.lastError());
    }

    try {
        saveTask(task);

        QSqlQuery resultQuery(database_);
        resultQuery.prepare(
            "INSERT INTO inspection_results "
            "(result_id, task_id, conclusion, engine_id, is_simulated, "
            "completed_at, summary) "
            "VALUES (:result_id, :task_id, :conclusion, :engine_id, "
            ":is_simulated, :completed_at, :summary)");
        resultQuery.bindValue(":result_id", toQString(result.id));
        resultQuery.bindValue(":task_id", toQString(result.taskId));
        resultQuery.bindValue(
            ":conclusion",
            QString::fromStdString(domain::toString(result.conclusion)));
        resultQuery.bindValue(":engine_id", toQString(result.engineId));
        resultQuery.bindValue(":is_simulated", result.isSimulated);
        resultQuery.bindValue(":completed_at", toQString(result.completedAt));
        resultQuery.bindValue(":summary", toQString(result.summary));
        if (!resultQuery.exec()) {
            throwSqlError(QStringLiteral("Cannot save inspection result"),
                          resultQuery.lastError());
        }

        QSqlQuery defectQuery(database_);
        defectQuery.prepare(
            "INSERT INTO defects "
            "(defect_id, result_id, type, x, y, width, height, description) "
            "VALUES (:defect_id, :result_id, :type, :x, :y, :width, :height, "
            ":description)");
        for (const domain::Defect& defect : result.defects) {
            defectQuery.bindValue(":defect_id", toQString(defect.id));
            defectQuery.bindValue(":result_id", toQString(result.id));
            defectQuery.bindValue(":type", toQString(defect.type));
            defectQuery.bindValue(":x", defect.x);
            defectQuery.bindValue(":y", defect.y);
            defectQuery.bindValue(":width", defect.width);
            defectQuery.bindValue(":height", defect.height);
            defectQuery.bindValue(":description", toQString(defect.description));
            if (!defectQuery.exec()) {
                throwSqlError(QStringLiteral("Cannot save inspection defect"),
                              defectQuery.lastError());
            }
        }

        if (!database_.commit()) {
            throwSqlError(QStringLiteral("Cannot commit inspection result"),
                          database_.lastError());
        }
    } catch (...) {
        database_.rollback();
        throw;
    }
}

std::optional<domain::InspectionRecord> SqliteRepository::findRecord(
    const std::string& taskId)
{
    QSqlQuery query(database_);
    query.prepare(
        "SELECT t.task_id, t.image_id, t.task_status, t.engine_id, t.created_at, "
        "t.started_at, t.finished_at, t.error_message, "
        "r.result_id, r.task_id, r.conclusion, r.engine_id, r.is_simulated, "
        "r.completed_at, r.summary "
        "FROM inspection_tasks t LEFT JOIN inspection_results r "
        "ON r.task_id = t.task_id WHERE t.task_id = :task_id");
    query.bindValue(":task_id", toQString(taskId));
    if (!query.exec()) {
        throwSqlError(QStringLiteral("Cannot find inspection record"), query.lastError());
    }
    if (!query.next()) {
        return std::nullopt;
    }

    domain::InspectionRecord record;
    record.task = readTask(query);
    if (!query.isNull(8)) {
        record.result = readResult(query, 8);

        QSqlQuery defectQuery(database_);
        defectQuery.prepare(
            "SELECT defect_id, type, x, y, width, height, description "
            "FROM defects WHERE result_id = :result_id ORDER BY defect_id");
        defectQuery.bindValue(":result_id", toQString(record.result->id));
        if (!defectQuery.exec()) {
            throwSqlError(QStringLiteral("Cannot load inspection defects"),
                          defectQuery.lastError());
        }
        while (defectQuery.next()) {
            domain::Defect defect;
            defect.id = toUtf8(defectQuery.value(0).toString());
            defect.type = toUtf8(defectQuery.value(1).toString());
            defect.x = defectQuery.value(2).toInt();
            defect.y = defectQuery.value(3).toInt();
            defect.width = defectQuery.value(4).toInt();
            defect.height = defectQuery.value(5).toInt();
            defect.description = toUtf8(defectQuery.value(6).toString());
            record.result->defects.push_back(std::move(defect));
        }
    }
    return record;
}

std::vector<domain::InspectionRecord> SqliteRepository::listRecords()
{
    QSqlQuery query(database_);
    if (!query.exec(
            "SELECT task_id FROM inspection_tasks ORDER BY created_at DESC")) {
        throwSqlError(QStringLiteral("Cannot list inspection records"),
                      query.lastError());
    }

    std::vector<domain::InspectionRecord> records;
    while (query.next()) {
        auto record = findRecord(toUtf8(query.value(0).toString()));
        if (record) {
            records.push_back(std::move(*record));
        }
    }
    return records;
}

QString SqliteRepository::absoluteImagePath(const domain::Image& image) const
{
    const QString relativePath = QDir::cleanPath(toQString(image.relativePath));
    if (QDir::isAbsolutePath(relativePath)
        || relativePath == QStringLiteral("..")
        || relativePath.startsWith(QStringLiteral("../"))) {
        throw std::runtime_error("Image record contains an invalid relative path.");
    }
    return QDir(dataDirectory_).filePath(relativePath);
}

QString SqliteRepository::dataDirectory() const
{
    return dataDirectory_;
}

} // namespace industrial_vision::infrastructure
