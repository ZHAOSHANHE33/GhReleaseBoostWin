#include "Models.h"

#include <QRegularExpression>
#include <QStringList>
#include <QSysInfo>
#include <algorithm>

namespace gb
{

QByteArray Asset::sha256() const
{
    static const QRegularExpression re(QStringLiteral("^sha256:([0-9a-fA-F]{64})$"));
    const auto m = re.match(digest);
    if (!m.hasMatch())
        return {};
    return QByteArray::fromHex(m.captured(1).toLatin1());
}

std::optional<std::array<int, 3>> parseVersion(QStringView text)
{
    if (text.startsWith(u'v'))
        text = text.mid(1);
    const auto parts = text.split(u'.');
    if (parts.isEmpty() || parts.size() > 4)
        return std::nullopt;
    std::array<int, 3> v{0, 0, 0};
    for (int i = 0; i < parts.size() && i < 3; ++i) {
        if (parts[i].isEmpty() || parts[i].size() > 6)
            return std::nullopt;
        for (QChar c : parts[i])
            if (c < u'0' || c > u'9')
                return std::nullopt;
        v[i] = parts[i].toInt();
    }
    return v;
}

bool isNewer(const QString& a, const QString& b)
{
    const auto va = parseVersion(a);
    const auto vb = parseVersion(b);
    return va && vb && *va > *vb;
}

RepoInput parseRepoInput(const QString& input)
{
    const QString s = input.trimmed();
    if (s.isEmpty())
        return {};

    // 定位 github.com/ —— 天然剥掉任意镜像前缀
    const int gh = s.indexOf(QStringLiteral("github.com/"), Qt::CaseInsensitive);
    if (gh < 0) {
        // owner/repo 简写
        const auto parts = s.split(u'/', Qt::SkipEmptyParts);
        if (parts.size() == 2 && !parts[0].contains(u'.'))
            return RepoInput{parts[0], parts[1], {}, {}};
        return {};
    }

    const QString after = s.mid(gh + QStringLiteral("github.com/").size());
    const auto parts = after.split(u'/', Qt::SkipEmptyParts);
    if (parts.size() < 2)
        return {};

    RepoInput r;
    r.owner = parts[0];
    r.repo = parts[1];

    // /releases/download/<tag>/<file>
    const int dl = parts.indexOf(QStringLiteral("download"));
    if (dl >= 0 && parts.size() >= dl + 3) {
        r.tag = parts[dl + 1];
        const QString file = parts.mid(dl + 2).join(u'/');
        const QString path = QStringLiteral("/") + r.owner + u'/' + r.repo +
                             QStringLiteral("/releases/download/") + r.tag + u'/' + file;
        r.directDownload = QUrl(QStringLiteral("https://github.com") + path);
    }
    // /releases/tag/<tag>
    const int ti = parts.indexOf(QStringLiteral("tag"));
    if (ti >= 0 && parts.size() >= ti + 2)
        r.tag = parts[ti + 1];

    return r;
}

namespace
{
QString cpuArch()
{
    return QSysInfo::currentCpuArchitecture();
}

// Windows 上可安装/可分发的包类型
bool isInstallable(const QString& name)
{
    static const QStringList exts{
        QStringLiteral("exe"), QStringLiteral("msi"), QStringLiteral("zip"),
        QStringLiteral("7z"),  QStringLiteral("appx"), QStringLiteral("msix")};
    const int dot = name.lastIndexOf(u'.');
    if (dot < 0)
        return false;
    return exts.contains(name.mid(dot + 1).toLower());
}
} // namespace

QList<RankedAsset> rankAssets(const QList<Asset>& assets)
{
    const QString arch = cpuArch();  // "x86_64" / "arm64" / "i386"
    QList<RankedAsset> out;
    out.reserve(assets.size());
    for (const auto& a : assets) {
        RankedAsset ra;
        ra.asset = a;
        const QString n = a.name.toLower();

        if (!isInstallable(a.name)) {
            ra.tag = AssetTag::NonInstaller;
            ra.badge = QStringLiteral("非安装包");
        } else {
            const bool isArm = n.contains(QStringLiteral("arm64")) || n.contains(QStringLiteral("aarch64"));
            const bool isX64 = n.contains(QStringLiteral("x86_64")) || n.contains(QStringLiteral("amd64")) ||
                               n.contains(QStringLiteral("x64"));
            const bool isX86 = n.contains(QStringLiteral("x86")) || n.contains(QStringLiteral("i386")) ||
                               n.contains(QStringLiteral("386"));
            const bool universal = n.contains(QStringLiteral("universal")) || n.contains(QStringLiteral("noarch"));

            if (arch == QStringLiteral("arm64") && isArm) {
                ra.tag = AssetTag::Recommended;
                ra.badge = QStringLiteral("推荐本机");
            } else if (arch == QStringLiteral("x86_64") && isX64) {
                ra.tag = AssetTag::Recommended;
                ra.badge = QStringLiteral("推荐本机");
            } else if (universal) {
                ra.tag = AssetTag::Universal;
                ra.badge = QStringLiteral("通用");
            } else if (arch == QStringLiteral("x86_64") && (isArm || isX86)) {
                ra.tag = AssetTag::OtherApk;
            } else {
                ra.tag = AssetTag::Unknown;
            }
        }
        out.append(ra);
    }

    // 排序：推荐 > 通用 > 其它 > 非安装包 > 未知
    auto weight = [](AssetTag t) {
        switch (t) {
        case AssetTag::Recommended:  return 0;
        case AssetTag::Universal:    return 1;
        case AssetTag::Unknown:      return 2;
        case AssetTag::OtherApk:     return 3;
        case AssetTag::NonInstaller: return 4;
        }
        return 5;
    };
    std::stable_sort(out.begin(), out.end(), [&](const RankedAsset& a, const RankedAsset& b) {
        return weight(a.tag) < weight(b.tag);
    });
    return out;
}

std::optional<Asset> pickBestAsset(const QList<Asset>& assets)
{
    const auto ranked = rankAssets(assets);
    for (const auto& r : ranked) {
        if (r.tag == AssetTag::Recommended)
            return r.asset;
    }
    for (const auto& r : ranked) {
        if (r.tag == AssetTag::Universal)
            return r.asset;
    }
    for (const auto& r : ranked) {
        if (r.tag == AssetTag::Unknown || r.tag == AssetTag::OtherApk)
            return r.asset;
    }
    return std::nullopt;
}

} // namespace gb
