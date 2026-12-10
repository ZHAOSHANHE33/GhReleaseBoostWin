#include "ReleaseRepository.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QUrlQuery>

namespace gb
{

namespace
{
constexpr int kTimeoutMs = 15000;

QNetworkRequest githubRequest(const QUrl& url, const QString& token)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GhReleaseBoost/1.0"));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    if (!token.isEmpty())
        req.setRawHeader("Authorization", ("Bearer " + token).toUtf8());
    req.setTransferTimeout(kTimeoutMs);
    return req;
}

QString cachePath(const QString& owner, const QString& repo)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return dir + QStringLiteral("/cache/%1_%2.json").arg(owner, repo);
}
} // namespace

ReleaseRepository::ReleaseRepository(QObject* parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this))
{
}

QList<Release> parseReleasesJson(const QByteArray& data)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray())
        return {};

    QList<Release> releases;
    for (const auto& v : doc.array()) {
        const QJsonObject obj = v.toObject();
        Release r;
        r.tag = obj.value(QStringLiteral("tag_name")).toString();
        r.title = obj.value(QStringLiteral("name")).toString();
        r.notes = obj.value(QStringLiteral("body")).toString();
        r.page = QUrl(obj.value(QStringLiteral("html_url")).toString());
        r.published = QDateTime::fromString(
            obj.value(QStringLiteral("published_at")).toString(), Qt::ISODate);
        r.draft = obj.value(QStringLiteral("draft")).toBool();
        r.prerelease = obj.value(QStringLiteral("prerelease")).toBool();
        if (r.tag.isEmpty())
            continue;
        for (const auto& av : obj.value(QStringLiteral("assets")).toArray()) {
            const QJsonObject a = av.toObject();
            Asset asset;
            asset.name = a.value(QStringLiteral("name")).toString();
            asset.url = QUrl(a.value(QStringLiteral("browser_download_url")).toString());
            asset.size = static_cast<qint64>(a.value(QStringLiteral("size")).toDouble());
            asset.digest = a.value(QStringLiteral("digest")).toString();
            asset.downloadCount = a.value(QStringLiteral("download_count")).toInt();
            if (!asset.name.isEmpty() && asset.url.isValid())
                r.assets.append(asset);
        }
        releases.append(r);
    }
    return releases;
}

QList<Release> parseReleasesAtom(const QByteArray& data)
{
    const QString xml = QString::fromUtf8(data);
    QList<Release> releases;

    // 每个 <entry> 一个版本
    static const QRegularExpression entryRe(
        QStringLiteral("<entry>(.*?)</entry>"), QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression titleRe(
        QStringLiteral("<title[^>]*>(.*?)</title>"), QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression linkRe(
        QStringLiteral("<link[^>]*href=\"([^\"]*)\"[^>]*/>"));
    static const QRegularExpression updatedRe(
        QStringLiteral("<updated>(.*?)</updated>"));

    auto it = entryRe.globalMatch(xml);
    while (it.hasNext()) {
        const QString body = it.next().captured(1);
        Release r;
        const auto tm = titleRe.match(body);
        if (tm.hasMatch())
            r.tag = tm.captured(1).trimmed();
        auto lm = linkRe.globalMatch(body);
        while (lm.hasNext()) {
            const QString href = lm.next().captured(1);
            if (href.contains(QStringLiteral("/releases/tag/"))) {
                r.page = QUrl(href);
                const QString marker = QStringLiteral("/releases/tag/");
                const int idx = href.indexOf(marker);
                if (idx >= 0)
                    r.tag = href.mid(idx + marker.size());
            }
        }
        const auto um = updatedRe.match(body);
        if (um.hasMatch())
            r.published = QDateTime::fromString(um.captured(1).trimmed(), Qt::ISODate);
        if (!r.tag.isEmpty())
            releases.append(r);
    }
    return releases;
}

QList<Asset> parseExpandedAssets(const QByteArray& html)
{
    const QString s = QString::fromUtf8(html);
    QList<Asset> assets;
    static const QRegularExpression re(
        QStringLiteral("href=\"(/[^\"]*/releases/download/[^\"]+)\"[^>]*>([^<]*)</a>"));
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString path = m.captured(1);
        Asset a;
        a.name = path.section(u'/', -1);
        a.url = QUrl(QStringLiteral("https://github.com") + path);
        if (a.name.isEmpty())
            continue;
        // 从同一行附近解析大小（如 "12.3 MB"）——尽力而为
        assets.append(a);
    }
    return assets;
}

QueryResult ReleaseRepository::readCache(const QString& owner, const QString& repo)
{
    QueryResult res;
    QFile f(cachePath(owner, repo));
    if (!f.open(QIODevice::ReadOnly))
        return res;
    const QByteArray data = f.readAll();
    const auto releases = parseReleasesJson(data);
    if (releases.isEmpty())
        return res;
    res.releases = releases;
    res.source = QStringLiteral("cache");
    return res;
}

void ReleaseRepository::writeCache(const QString& owner, const QString& repo,
                                   const QList<Release>& releases)
{
    QJsonArray arr;
    for (const auto& r : releases) {
        QJsonObject o;
        o[QStringLiteral("tag_name")] = r.tag;
        o[QStringLiteral("name")] = r.title;
        o[QStringLiteral("body")] = r.notes;
        o[QStringLiteral("html_url")] = r.page.toString();
        o[QStringLiteral("published_at")] = r.published.toString(Qt::ISODate);
        o[QStringLiteral("draft")] = r.draft;
        o[QStringLiteral("prerelease")] = r.prerelease;
        QJsonArray aa;
        for (const auto& a : r.assets) {
            QJsonObject ao;
            ao[QStringLiteral("name")] = a.name;
            ao[QStringLiteral("browser_download_url")] = a.url.toString();
            ao[QStringLiteral("size")] = static_cast<double>(a.size);
            ao[QStringLiteral("digest")] = a.digest;
            ao[QStringLiteral("download_count")] = a.downloadCount;
            aa.append(ao);
        }
        o[QStringLiteral("assets")] = aa;
        arr.append(o);
    }
    const QString path = cachePath(owner, repo);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(arr).toJson());
}

void ReleaseRepository::query(const QString& owner, const QString& repo, bool force,
                              std::function<void(QueryResult)> cb)
{
    if (!force) {
        const auto cached = readCache(owner, repo);
        if (!cached.releases.isEmpty()) {
            cb(cached);
            return;
        }
    }
    apiRequest(owner, repo, cb);
}

void ReleaseRepository::apiRequest(const QString& owner, const QString& repo,
                                   std::function<void(QueryResult)> cb, int attempt)
{
    const QUrl url(QStringLiteral("https://api.github.com/repos/%1/%2/releases?per_page=30")
                       .arg(owner, repo));
    QNetworkReply* reply = m_net->get(githubRequest(url, m_token));
    connect(reply, &QNetworkReply::finished, this, [this, reply, owner, repo, cb, attempt] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = reply->readAll();

        if (status == 200) {
            const auto releases = parseReleasesJson(data);
            if (!releases.isEmpty()) {
                writeCache(owner, repo, releases);
                cb(QueryResult{releases, QStringLiteral("api"), {}, false});
                return;
            }
        }
        if ((status == 403 || status == 429) && attempt == 0) {
            // 被限流，无 token 时直奔网页端点
            webRequest(owner, repo, cb);
            return;
        }
        // API 失败（无 token、限流、网络），走网页端点兜底
        webRequest(owner, repo, cb);
    });
}

void ReleaseRepository::webRequest(const QString& owner, const QString& repo,
                                   std::function<void(QueryResult)> cb)
{
    // 第一步：releases.atom 拿版本列表
    const QUrl url(QStringLiteral("https://github.com/%1/%2/releases.atom").arg(owner, repo));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GhReleaseBoost/1.0"));
    req.setTransferTimeout(kTimeoutMs);
    QNetworkReply* reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, owner, repo, cb] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200) {
            const auto cached = readCache(owner, repo);
            if (!cached.releases.isEmpty()) {
                cb(cached);
            } else {
                cb(QueryResult{{}, {}, QStringLiteral("无法访问 GitHub（API 与网页端点均失败）"), true});
            }
            return;
        }
        auto releases = parseReleasesAtom(reply->readAll());
        if (releases.isEmpty()) {
            cb(QueryResult{{}, {}, QStringLiteral("未解析到任何 Release"), false});
            return;
        }
        QStringList tags;
        for (const auto& r : releases)
            tags.append(r.tag);
        if (tags.size() > 10)
            tags = tags.mid(0, 10);  // 只展开最近 10 个，控制请求数
        auto shared = std::make_shared<QList<Release>>(releases);
        fetchExpandedAssets(owner, repo, tags, shared, cb);
    });
}

void ReleaseRepository::fetchExpandedAssets(const QString& owner, const QString& repo,
                                            const QStringList& tags,
                                            std::shared_ptr<QList<Release>> releases,
                                            std::function<void(QueryResult)> cb, int index)
{
    if (index >= tags.size()) {
        writeCache(owner, repo, *releases);
        cb(QueryResult{*releases, QStringLiteral("web"), {}, false});
        return;
    }
    const QString tag = tags.at(index);
    const QUrl url(QStringLiteral("https://github.com/%1/%2/releases/expanded_assets/%3")
                       .arg(owner, repo, tag));
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("GhReleaseBoost/1.0"));
    req.setTransferTimeout(kTimeoutMs);
    QNetworkReply* reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, owner, repo, tags, releases, cb, index, tag] {
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200) {
            const auto assets = parseExpandedAssets(reply->readAll());
            for (auto& r : *releases) {
                if (r.tag == tag)
                    r.assets = assets;
            }
        }
        fetchExpandedAssets(owner, repo, tags, releases, cb, index + 1);
    });
}

} // namespace gb
