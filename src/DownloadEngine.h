#pragma once

#include "Models.h"
#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QFile>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QTimer>
#include <QUrl>

namespace gb
{

struct DownloadStatus {
    enum State { Idle, Probing, Downloading, Paused, Done, Failed, Canceled } state = Idle;
    qint64 received = 0;
    qint64 total = 0;
    qint64 speedBps = 0;
    QString sourceLabel;
    QString error;
    bool resumed = false;
};

struct Mirror {
    const char* label;
    const char* prefix;
};

// 公共镜像前缀（社区服务，会变动，可被自定义覆盖）
inline const QList<Mirror> kMirrors = {
    {"ghfast.top", "https://ghfast.top/"},
    {"ghproxy.net", "https://ghproxy.net/"},
    {"gh-proxy.com", "https://gh-proxy.com/"},
    {"github.moeyy.xyz", "https://github.moeyy.xyz/"},
};

// 多源测速下载引擎：并发 Range 探测 → 按实测速率排序 → 慢速换源 → .part 断点续传 → SHA-256 校验
class DownloadEngine : public QObject
{
    Q_OBJECT
public:
    explicit DownloadEngine(QObject* parent = nullptr);
    ~DownloadEngine() override;

    void start(const Asset& asset, const QString& destDir, const QString& expectedSha256);
    void cancel();
    void setMirrors(const QList<Mirror>& mirrors) { m_mirrors = mirrors; }

    DownloadStatus status() const { return m_status; }
    QString finalPath() const { return m_finalPath; }

signals:
    void statusChanged(const DownloadStatus& status);
    void finished(const QString& path, bool ok, const QString& error);

private:
    struct Source { QString label; QUrl url; };

    void probeSources();
    void startFastestSource();
    void beginAttempt();
    void onReadyRead();
    void onFinished(QNetworkReply* reply);
    void emitStatus();
    void setState(DownloadStatus::State state, const QString& error = {});

    QNetworkAccessManager* m_net;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    QList<Mirror> m_mirrors;
    QList<Source> m_sources;
    QList<qint64> m_probes;
    int m_probesPending = 0;
    int m_sourceIndex = 0;

    Asset m_asset;
    QString m_destDir;
    QString m_expectedSha;
    QByteArray m_expectedDigest;
    QFile* m_file = nullptr;
    QNetworkReply* m_reply = nullptr;
    QString m_finalPath;
    DownloadStatus m_status;

    qint64 m_attemptBytes = 0;
    qint64 m_windowBytes = 0;
    qint64 m_received = 0;
    QElapsedTimer m_windowClock;
    bool m_rangeChecked = false;
    bool m_cancelRequested = false;
};

} // namespace gb
