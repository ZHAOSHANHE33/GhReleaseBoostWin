#pragma once

#include <QString>
#include <QUrl>
#include <QDateTime>
#include <QList>
#include <QByteArray>
#include <optional>
#include <array>

namespace gb
{

// 一个 Release 资产（下载项）
struct Asset {
    QString name;
    QUrl url;            // 官方直链
    qint64 size = 0;
    QString digest;      // "sha256:hex"
    int downloadCount = 0;
    QByteArray sha256() const; // 解析 digest 为 32 字节，失败返回空
};

// 一个 Release
struct Release {
    QString tag;
    QString title;
    QString notes;
    QUrl page;
    QDateTime published;
    QList<Asset> assets;
    bool draft = false;
    bool prerelease = false;
};

// 解析用户输入的链接
struct RepoInput {
    QString owner;
    QString repo;
    QUrl directDownload;   // 若输入是单个 download 链接，这里非空
    QString tag;           // 若输入指定了 tag，这里非空
    bool valid() const { return !owner.isEmpty() && !repo.isEmpty(); }
};

RepoInput parseRepoInput(const QString& input);

// 版本比较：a 是否比 b 新（x.y.z）
bool isNewer(const QString& a, const QString& b);
std::optional<std::array<int, 3>> parseVersion(QStringView text);

// ABI / 平台推荐（Windows）
enum class AssetTag {
    Recommended,   // 命中本机架构，推荐
    Universal,     // 通用包（x86_64 视为 Windows 通用）
    OtherApk,      // 其它架构
    NonInstaller,  // 非可安装文件（源码包、校验文件等）
    Unknown,       // 无法判断
};

struct RankedAsset {
    Asset asset;
    AssetTag tag = AssetTag::Unknown;
    QString badge;   // "推荐本机" / "通用" / "非安装包"
};

// 对资产按当前设备平台排序并打标签
QList<RankedAsset> rankAssets(const QList<Asset>& assets);

// 从一批资产中挑出最适合自更新的包（Windows .zip / .exe）
std::optional<Asset> pickBestAsset(const QList<Asset>& assets);

} // namespace gb
