#include "DownloadEngine.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>

namespace gb
{
namespace
{
constexpr qint64 kProbeBytes = 48 * 1024;
constexpr qint64 kMinProbeBytes = 8 * 1024;
constexpr int kProbeTimeoutMs = 6000;
constexpr int kSpeedWindowMs = 8000;
constexpr qint64 kMinSpeedBps = 12 * 1024;
constexpr int kStallMs = 30000;

QByteArray hexToDigest(const QString& s)
{
    if (s.isEmpty())
        return {};
    // 支持 "sha256:hex" / "hex" / "hex  filename"
    QString t = s.trimmed();
    if (t.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive))
        t = t.mid(7);
    t = t.section(QChar::Space, 0, 0);
    static const QRegularExpression re(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (!re.match(t).hasMatch())
        return {};
    return QByteArray::fromHex(t.toLatin1());
}
} // namespace

DownloadEngine::DownloadEngine(QObject* parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this))
{
}

DownloadEngine::~DownloadEngine()
{
    if (m_reply)
        m_reply->abort();
    if (m_file) {
        if (m_file->isOpen())
            m_file->close();
        delete m_file;
    }
}

void DownloadEngine::setState(DownloadStatus::State state, const QString& error)
{
    m_status.state = state;
    m_status.error = error;
    emitStatus();
}

void DownloadEngine::emitStatus()
{
    emit statusChanged(m_status);
}

void DownloadEngine::start(const Asset& asset, const QString& destDir, const QString& expectedSha)
{
    cancel();
    m_asset = asset;
    m_destDir = destDir;
    m_expectedSha = expectedSha;
    m_expectedDigest = hexToDigest(expectedSha);
    m_finalPath.clear();
    m_cancelRequested = false;
    m_status = DownloadStatus{};
    m_status.total = asset.size;
    m_sourceIndex = 0;

    // 构造来源：官方直连 + 各镜像前缀（镜像在最前，命中率更高时由测速决定）
    m_sources.clear();
    const QString original = asset.url.toString();
    for (const auto& mirror : m_mirrors)
        m_sources.append({QString::fromLatin1(mirror.label),
                          QUrl(QString::fromLatin1(mirror.prefix) + original)});
    m_sources.append({QStringLiteral("GitHub直连"), asset.url});

    const QString partPath = QDir(destDir).filePath(asset.name + QStringLiteral(".part"));
    if (m_file) {
        if (m_file->isOpen())
            m_file->close();
        delete m_file;
    }
    m_file = new QFile(partPath);
    QDir().mkpath(destDir);

    m_hash.reset();
    m_received = 0;
    m_status.received = 0;
    m_status.speedBps = 0;
    setState(DownloadStatus::Probing);
    probeSources();
}

void DownloadEngine::probeSources()
{
    if (m_sources.isEmpty()) {
        beginAttempt();
        return;
    }
    m_probes = QList<qint64>(m_sources.size(), 0);
    m_probesPending = m_sources.size();
    for (int i = 0; i < m_sources.size(); ++i) {
        QNetworkRequest req(m_sources.at(i).url);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GhReleaseBoost/1.0"));
        req.setRawHeader("Range",
                         QByteArrayLiteral("bytes=0-") + QByteArray::number(kProbeBytes - 1));
        req.setTransferTimeout(kProbeTimeoutMs);
        QNetworkReply* reply = m_net->get(req);
        auto* clock = new QElapsedTimer;
        clock->start();
        connect(reply, &QNetworkReply::finished, this,
                [this, reply, clock, i] {
            const QByteArray bytes = reply->readAll();
            const qint64 elapsed = clock->elapsed();
            delete clock;
            reply->deleteLater();
            m_probes[i] = (bytes.size() < kMinProbeBytes || elapsed <= 0)
                              ? 0 : bytes.size() * 1000 / elapsed;
            if (--m_probesPending > 0)
                return;
            // 按实测速率排序，探测失败的排最后但仍尝试
            QList<int> order;
            for (int j = 0; j < m_sources.size(); ++j)
                order.append(j);
            std::stable_sort(order.begin(), order.end(),
                             [this](int a, int b) { return m_probes.at(a) > m_probes.at(b); });
            QList<Source> ranked;
            for (int j : order)
                ranked.append(m_sources.at(j));
            m_sources = ranked;
            m_sourceIndex = 0;
            beginAttempt();
        });
    }
}

void DownloadEngine::beginAttempt()
{
    if (m_cancelRequested || m_sources.isEmpty() || m_sourceIndex >= m_sources.size())
        return;
    if (!m_asset.url.isValid())
        return;

    const Source src = m_sources.at(m_sourceIndex);
    m_status.sourceLabel = src.label;

    qint64 offset = m_file->exists() ? m_file->size() : 0;
    if (offset < 0 || offset >= m_asset.size)
        offset = 0;
    const bool resuming = offset > 0;

    if (resuming) {
        if (!m_file->open(QIODevice::ReadWrite) || !m_file->seek(offset)) {
            setState(DownloadStatus::Failed, QStringLiteral("文件无法打开"));
            emit finished({}, false, m_status.error);
            return;
        }
        // 续传前重算已有字节的摘要（跨进程/换源都可靠），保证最终 SHA-256 正确。
        m_hash.reset();
        if (m_file->seek(0)) {
            qint64 remain = offset;
            while (remain > 0) {
                const QByteArray chunk = m_file->read(std::min<qint64>(remain, 1024 * 1024));
                if (chunk.isEmpty())
                    break;
                m_hash.addData(chunk);
                remain -= chunk.size();
            }
            m_file->seek(offset);
        }
    } else {
        if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            setState(DownloadStatus::Failed, QStringLiteral("文件无法写入"));
            emit finished({}, false, m_status.error);
            return;
        }
        m_hash.reset();
        m_received = 0;
    }

    m_attemptBytes = 0;
    m_windowBytes = 0;
    m_windowClock.restart();
    m_status.speedBps = 0;
    m_status.resumed = resuming;
    m_rangeChecked = false;
    m_status.received = offset;
    setState(DownloadStatus::Downloading);

    QNetworkRequest req(src.url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GhReleaseBoost/1.0"));
    req.setTransferTimeout(kStallMs);
    if (resuming)
        req.setRawHeader("Range",
                         "bytes=" + QByteArray::number(offset) + "-");

    m_reply = m_net->get(req);
    QNetworkReply* reply = m_reply;
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (m_reply == reply)
            onReadyRead();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        if (m_reply == reply)
            onFinished(reply);
    });
}

void DownloadEngine::onReadyRead()
{
    if (!m_reply)
        return;
    const QByteArray data = m_reply->readAll();
    if (data.isEmpty())
        return;

    // 源忽略 Range 返回 200 且我们已从断点续传 → 从头重写
    if (!m_rangeChecked) {
        m_rangeChecked = true;
        if (m_status.received > 0 &&
            m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            if (!m_file->resize(0) || !m_file->seek(0)) {
                m_reply->abort();
                return;
            }
            m_hash.reset();
            m_received = 0;
            m_status.received = 0;
        }
    }
    if (m_file->write(data) != data.size()) {
        m_reply->abort();
        return;
    }
    m_received += data.size();
    m_attemptBytes += data.size();
    m_windowBytes += data.size();
    m_hash.addData(data);
    m_status.received = m_received;
    emitStatus();

    // 8 秒窗口算速率，低于 12KB/s 且还有后续源 → 换源（.part 保留，下个源续传）
    if (m_windowClock.elapsed() >= kSpeedWindowMs) {
        const qint64 elapsed = m_windowClock.elapsed();
        m_status.speedBps = m_windowBytes * 1000 / std::max<qint64>(1, elapsed);
        m_windowClock.restart();
        m_windowBytes = 0;
        emitStatus();
        if (m_received < m_asset.size && m_sourceIndex + 1 < m_sources.size() &&
            m_status.speedBps < kMinSpeedBps) {
            m_reply->abort();
        }
    }
}

void DownloadEngine::onFinished(QNetworkReply* reply)
{
    if (!m_file)
        return;
    m_reply = nullptr;
    reply->deleteLater();
    if (m_file->isOpen())
        m_file->close();

    const bool canceled = m_cancelRequested;
    const bool networkErr = reply->error() != QNetworkReply::NoError;

    // 取消：删掉 .part
    if (canceled) {
        if (m_file->exists())
            m_file->remove();
        setState(DownloadStatus::Canceled);
        emit finished({}, false, QStringLiteral("已取消"));
        return;
    }

    QString reason;
    if (networkErr)
        reason = (m_received > m_asset.size && m_asset.size > 0) ? QStringLiteral("size") : QStringLiteral("network");
    else if (m_asset.size > 0 && m_received != m_asset.size)
        reason = QStringLiteral("size");
    else if (!m_expectedDigest.isEmpty() && m_hash.result() != m_expectedDigest)
        reason = QStringLiteral("digest");

    if (!reason.isEmpty()) {
        // 校验失败（digest）不换源——文件可能被篡改；网络/尺寸问题才换源
        if (reason != QStringLiteral("digest") && m_sourceIndex + 1 < m_sources.size()) {
            ++m_sourceIndex;
            beginAttempt();
            return;
        }
        if (m_file->exists())
            m_file->remove();
        const QString err = reason == QStringLiteral("digest")
                                ? QStringLiteral("SHA-256 校验失败，文件可能已损坏或被篡改")
                                : (reason == QStringLiteral("size") ? QStringLiteral("文件大小不符") : QStringLiteral("网络中断"));
        setState(DownloadStatus::Failed, err);
        emit finished({}, false, err);
        return;
    }

    // 成功：.part → 正式文件名
    const QString part = m_file->fileName();
    const QString finalPath = QDir(m_destDir).filePath(m_asset.name);
    if (QFile::exists(finalPath))
        QFile::remove(finalPath);
    if (!QFile::rename(part, finalPath)) {
        if (m_file->exists())
            m_file->remove();
        setState(DownloadStatus::Failed, QStringLiteral("无法保存文件"));
        emit finished({}, false, m_status.error);
        return;
    }
    m_finalPath = finalPath;
    m_status.received = m_received;
    m_status.speedBps = 0;
    setState(DownloadStatus::Done);
    emit finished(finalPath, true, {});
}

void DownloadEngine::cancel()
{
    if (m_reply) {
        m_cancelRequested = true;
        m_reply->abort();
    }
}

} // namespace gb
