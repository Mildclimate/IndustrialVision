#include "infrastructure/file_logger.h"

#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>
#include <QLoggingCategory>

#include <memory>
#include <stdexcept>

namespace industrial_vision::infrastructure {
namespace {

QMutex loggerMutex;
std::unique_ptr<QFile> logFile;

void messageHandler(
    QtMsgType type,
    const QMessageLogContext& context,
    const QString& message)
{
    QMutexLocker lock(&loggerMutex);
    if (!logFile || !logFile->isOpen()) {
        return;
    }

    QTextStream stream(logFile.get());
    stream << qFormatLogMessage(type, context, message) << Qt::endl;
    stream.flush();
}

} // namespace

void initializeFileLogging(const QString& dataDirectory)
{
    const QString logDirectory = QDir(dataDirectory).filePath(QStringLiteral("logs"));
    if (!QDir().mkpath(logDirectory)) {
        throw std::runtime_error("Cannot create the application log directory.");
    }

    auto file = std::make_unique<QFile>(
        QDir(logDirectory).filePath(QStringLiteral("industrialvision.log")));
    if (!file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        throw std::runtime_error("Cannot open the application log file.");
    }

    {
        QMutexLocker lock(&loggerMutex);
        logFile = std::move(file);
    }
    qInstallMessageHandler(messageHandler);
}

} // namespace industrial_vision::infrastructure
