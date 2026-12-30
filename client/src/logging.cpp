#include "logging.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>

#include <cstdio>

namespace {

QMutex g_mutex;
QFile g_file;
QString g_logDir;
QString g_logFile;
QtMessageHandler g_prevHandler = nullptr;
thread_local bool g_inHandler = false;

void writeLine(const char* level, const QString& tag, const QString& msg) {
    const QString line = QStringLiteral("[%1] [%2] [%3] %4")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                  QLatin1String(level), tag, msg);
    {
        QMutexLocker lock(&g_mutex);
        if (g_file.isOpen()) {
            g_file.write(line.toUtf8());
            g_file.write("\n");
            g_file.flush();
        }
    }
    if (qEnvironmentVariableIsSet("HZH_LOG_STDERR")) {
        std::fprintf(stderr, "%s\n", line.toUtf8().constData());
        std::fflush(stderr);
    }
}

void messageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
    if (g_inHandler) return;
    g_inHandler = true;
    const char* level = "INFO";
    switch (type) {
        case QtDebugMsg: level = "DBG"; break;
        case QtInfoMsg: level = "INFO"; break;
        case QtWarningMsg: level = "WARN"; break;
        case QtCriticalMsg: level = "ERR"; break;
        case QtFatalMsg: level = "FATAL"; break;
    }
    const QString tag = (ctx.category && *ctx.category)
        ? QStringLiteral("Qt/%1").arg(QString::fromLatin1(ctx.category))
        : QStringLiteral("Qt");
    QString text = msg;
    if (ctx.file) {
        text += QStringLiteral(" (%1:%2)").arg(QString::fromLatin1(ctx.file)).arg(ctx.line);
    }
    writeLine(level, tag, text);
    if (g_prevHandler) g_prevHandler(type, ctx, msg);
    g_inHandler = false;
}

}  // namespace

namespace Log {

void init(const QString& dir) {
    {
        QMutexLocker lock(&g_mutex);
        if (g_file.isOpen()) return;
        g_logDir = dir.isEmpty()
            ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/logs")
            : dir;
        QDir().mkpath(g_logDir);
        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        g_logFile = QStringLiteral("%1/hzh-remote-%2.log").arg(g_logDir, stamp);
        g_file.setFileName(g_logFile);
        if (!g_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            g_logFile.clear();
            return;
        }
        g_prevHandler = qInstallMessageHandler(messageHandler);
    }
    info(QStringLiteral("Log"), QStringLiteral("日志文件：%1").arg(logFilePath()));
}

QString logDir() {
    QMutexLocker lock(&g_mutex);
    return g_logDir;
}

QString logFilePath() {
    QMutexLocker lock(&g_mutex);
    return g_logFile;
}

void info(const QString& tag, const QString& message) { writeLine("INFO", tag, message); }
void warn(const QString& tag, const QString& message) { writeLine("WARN", tag, message); }
void error(const QString& tag, const QString& message) { writeLine("ERR", tag, message); }
void debug(const QString& tag, const QString& message) { writeLine("DBG", tag, message); }

}  // namespace Log
