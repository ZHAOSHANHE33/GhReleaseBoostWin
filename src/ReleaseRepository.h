#pragma once

#include "Models.h"
#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonDocument>
#include <functional>
#include <memory>

namespace gb
{

struct QueryResult {
    QList<Release> releases;
    QString source;      // "api" / "web" / "cache"
    QString error;
    bool limited = false; // GitHub 限流
};

class ReleaseRepository : public QObject
{
    Q_OBJECT
public:
    explicit ReleaseRepository(QObject* parent = nullptr);

    // 查询仓库的 Release 列表。callback 在结果就绪时调用（最多一次）。
    void query(const QString& owner, const QString& repo, bool force,
               std::function<void(QueryResult)> callback);

    void setToken(const QString& token) { m_token = token; }
    QString token() const { return m_token; }

private:
    void apiRequest(const QString& owner, const QString& repo,
                    std::function<void(QueryResult)> cb, int attempt = 0);
    void webRequest(const QString& owner, const QString& repo,
                    std::function<void(QueryResult)> cb);
    void fetchExpandedAssets(const QString& owner, const QString& repo,
                             const QStringList& tags, std::shared_ptr<QList<Release>> releases,
                             std::function<void(QueryResult)> cb, int index = 0);

    QueryResult readCache(const QString& owner, const QString& repo);
    void writeCache(const QString& owner, const QString& repo, const QList<Release>& releases);

    QNetworkAccessManager* m_net;
    QString m_token;
};

// JSON / atom 解析（供内部与测试使用）
QList<Release> parseReleasesJson(const QByteArray& data);
QList<Release> parseReleasesAtom(const QByteArray& data);
QList<Asset> parseExpandedAssets(const QByteArray& html);

} // namespace gb
