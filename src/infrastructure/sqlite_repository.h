#pragma once

#include "application/ports.h"

#include <QSqlDatabase>
#include <QString>

namespace industrial_vision::infrastructure {

class SqliteRepository final
    : public application::IImageRepository
    , public application::IInspectionRepository {
public:
    explicit SqliteRepository(QString dataDirectory);
    ~SqliteRepository() override;

    SqliteRepository(const SqliteRepository&) = delete;
    SqliteRepository& operator=(const SqliteRepository&) = delete;

    domain::Image importImage(const std::string& sourcePath) override;
    std::optional<domain::Image> findImage(const std::string& imageId) override;
    std::vector<domain::Image> listImages() override;

    void saveTask(const domain::InspectionTask& task) override;
    void saveCompletedInspection(
        const domain::InspectionTask& task,
        const domain::InspectionResult& result) override;
    std::optional<domain::InspectionRecord> findRecord(
        const std::string& taskId) override;
    std::vector<domain::InspectionRecord> listRecords() override;

    QString absoluteImagePath(const domain::Image& image) const;
    QString dataDirectory() const;

private:
    void initializeSchema();
    void recoverInterruptedTasks();

    QString dataDirectory_;
    QString connectionName_;
    QSqlDatabase database_;
};

} // namespace industrial_vision::infrastructure
