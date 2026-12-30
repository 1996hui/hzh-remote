#pragma once

#include <QString>

// Thread-safe file logger. All modules write to one timestamped log file per run
// (e.g. %LOCALAPPDATA%/Hzh/HzhRemote/logs/hzh-remote-20261229-173000.log).
// Calls are no-ops until Log::init() has been called (so unit tests stay quiet).
namespace Log {

void init(const QString& dir = QString());
QString logDir();
QString logFilePath();

void info(const QString& tag, const QString& message);
void warn(const QString& tag, const QString& message);
void error(const QString& tag, const QString& message);
void debug(const QString& tag, const QString& message);

}  // namespace Log
