#pragma once

#include <QString>
#include <functional>
#include <atomic>

struct StringScanResult {
    qint64 count = 0;
    qint64 bytesRead = 0;
    qint64 totalBytes = 0;
    bool cancelled = false;
    QString error;
};

class StringScanner {
public:
    using ProgressCallback = std::function<void(qint64, qint64, qint64)>;

    static StringScanResult scanFile(const QString &sourcePath,
                                     const QString &databasePath,
                                     const std::atomic_bool &cancel,
                                     ProgressCallback progress = {});
};
