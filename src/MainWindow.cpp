#include "MainWindow.h"
#include "ReleaseRepository.h"

#include <QApplication>
#include <QGuiApplication>
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QLabel>
#include <QProgressBar>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QClipboard>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QDesktopServices>
#include <QUrl>
#include <QSettings>
#include <QStyleHints>
#include <QStyle>
#include <QHeaderView>
#include <QTimer>
#include <QDateTime>
#include <QFont>
#include <QBrush>
#include <QColor>
#include <QPalette>

namespace gb
{
namespace
{
QString humanSize(qint64 bytes)
{
    if (bytes <= 0)
        return QStringLiteral("—");
    static const char* units[] = {"B", "KB", "MB", "GB"};
    double v = double(bytes);
    int i = 0;
    while (v >= 1024 && i < 3) { v /= 1024; ++i; }
    return QStringLiteral("%1 %2").arg(QString::number(v, 'f', v < 10 ? 1 : 0)).arg(units[i]);
}

QString humanSpeed(qint64 bps)
{
    if (bps <= 0)
        return {};
    return humanSize(bps) + QStringLiteral("/s");
}
} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    m_repo = new ReleaseRepository(this);
    m_engine = new DownloadEngine(this);
    m_engine->setMirrors(kMirrors);

    QSettings settings;
    m_repo->setToken(settings.value(QStringLiteral("token")).toString());

    buildUi();
    applyTheme();

    connect(m_engine, &DownloadEngine::statusChanged, this, &MainWindow::onDownloadStatus);
    connect(m_engine, &DownloadEngine::finished, this, &MainWindow::onDownloadFinished);

    // 监听系统主题变化
    if (auto* hints = QGuiApplication::styleHints()) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this] { applyTheme(); });
    }
}

MainWindow::~MainWindow() = default;

void MainWindow::buildUi()
{
    setWindowTitle(QStringLiteral("GhReleaseBoost · Release 加速下载"));
    resize(820, 680);

    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(10);

    // 顶部输入行
    auto* inputRow = new QHBoxLayout;
    m_input = new QLineEdit;
    m_input->setPlaceholderText(
        QStringLiteral("粘贴 GitHub 仓库链接或 release 链接，如 https://github.com/owner/repo"));
    m_input->setClearButtonEnabled(true);

    auto* pasteBtn = new QPushButton(QStringLiteral("粘贴"));
    m_queryBtn = new QPushButton(QStringLiteral("查询"));
    m_queryBtn->setDefault(true);
    m_downloadsBtn = new QPushButton(QStringLiteral("下载管理"));
    auto* updateBtn = new QPushButton(QStringLiteral("检查更新"));
    m_settingsBtn = new QPushButton(QStringLiteral("设置"));

    inputRow->addWidget(m_input, 1);
    inputRow->addWidget(pasteBtn);
    inputRow->addWidget(m_queryBtn);
    inputRow->addWidget(m_downloadsBtn);
    inputRow->addWidget(updateBtn);
    inputRow->addWidget(m_settingsBtn);
    root->addLayout(inputRow);

    m_hint = new QLabel(QStringLiteral("输入仓库链接后点击查询，列出全部 Release 与资产。"));
    m_hint->setWordWrap(true);
    root->addWidget(m_hint);

    // 下载进度条
    m_progressBox = new QWidget;
    auto* pbLayout = new QVBoxLayout(m_progressBox);
    pbLayout->setContentsMargins(0, 0, 0, 0);
    m_progressLabel = new QLabel;
    m_progressBar = new QProgressBar;
    m_progressBar->setRange(0, 100);
    pbLayout->addWidget(m_progressLabel);
    pbLayout->addWidget(m_progressBar);
    m_progressBox->setVisible(false);
    root->addWidget(m_progressBox);

    // Release 树
    m_tree = new QTreeWidget;
    m_tree->setColumnCount(2);
    m_tree->setHeaderLabels({QStringLiteral("版本 / 资产"), QStringLiteral("大小")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->setAlternatingRowColors(true);
    m_tree->setAnimated(true);
    root->addWidget(m_tree, 1);

    setCentralWidget(central);

    connect(m_queryBtn, &QPushButton::clicked, this, &MainWindow::doQuery);
    connect(m_input, &QLineEdit::returnPressed, this, &MainWindow::doQuery);
    connect(pasteBtn, &QPushButton::clicked, this, [this] {
        m_input->setText(QGuiApplication::clipboard()->text());
    });
    connect(m_downloadsBtn, &QPushButton::clicked, this, &MainWindow::openDownloads);
    connect(updateBtn, &QPushButton::clicked, this, &MainWindow::checkSelfUpdate);
    connect(m_settingsBtn, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (item->data(0, Qt::UserRole).toString() == QStringLiteral("release"))
            expandRelease(item);
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
        if (it->data(0, Qt::UserRole).toString() != QStringLiteral("asset"))
            return;
        const int ri = it->data(0, Qt::UserRole + 1).toInt();
        if (ri < 0 || ri >= m_releases.size())
            return;
        const auto ranked = rankAssets(m_releases.at(ri).assets);
        const int ki = it->data(0, Qt::UserRole + 2).toInt();
        if (ki >= 0 && ki < ranked.size())
            startDownload(ranked.at(ki).asset, m_currentOwner, m_currentRepo);
    });
}

void MainWindow::applyTheme()
{
    // Qt 6.5+ 跟随系统深浅色
    bool dark = false;
    if (auto* hints = QGuiApplication::styleHints())
        dark = hints->colorScheme() == Qt::ColorScheme::Dark;
    m_darkMode = dark;
    qApp->setStyle(QStringLiteral("Fusion"));
    if (dark) {
        auto pal = QPalette();
        pal.setColor(QPalette::Window, QColor(30, 30, 32));
        pal.setColor(QPalette::WindowText, QColor(230, 230, 235));
        pal.setColor(QPalette::Base, QColor(24, 24, 26));
        pal.setColor(QPalette::AlternateBase, QColor(36, 36, 40));
        pal.setColor(QPalette::Text, QColor(230, 230, 235));
        pal.setColor(QPalette::Button, QColor(45, 45, 50));
        pal.setColor(QPalette::ButtonText, QColor(230, 230, 235));
        pal.setColor(QPalette::Highlight, QColor(70, 130, 220));
        pal.setColor(QPalette::HighlightedText, Qt::white);
        pal.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 120, 125));
        qApp->setPalette(pal);
    } else {
        qApp->setPalette(qApp->style()->standardPalette());
    }
}

void MainWindow::clearInput()
{
    m_input->clear();
}

void MainWindow::doQuery()
{
    const QString text = m_input->text().trimmed();
    if (text.isEmpty()) {
        m_hint->setText(QStringLiteral("请先粘贴一个 GitHub 链接。"));
        return;
    }
    const RepoInput parsed = parseRepoInput(text);
    if (!parsed.valid()) {
        m_hint->setText(QStringLiteral("无法识别链接，请检查格式。"));
        return;
    }
    m_currentOwner = parsed.owner;
    m_currentRepo = parsed.repo;
    m_queryBtn->setEnabled(false);
    m_hint->setText(QStringLiteral("正在查询 %1/%2 …").arg(parsed.owner, parsed.repo));

    m_repo->query(parsed.owner, parsed.repo, true, [this, parsed](QueryResult res) {
        m_queryBtn->setEnabled(true);
        if (!res.error.isEmpty() && res.releases.isEmpty()) {
            m_hint->setText(QStringLiteral("查询失败：") + res.error);
            return;
        }
        fillReleases(res.releases);
        QString src = res.source == QStringLiteral("api") ? QStringLiteral("API")
                   : res.source == QStringLiteral("web") ? QStringLiteral("网页端点")
                   : QStringLiteral("本地缓存");
        m_hint->setText(QStringLiteral("%1/%2 · 共 %3 个 Release · 来源：%4")
                            .arg(parsed.owner, parsed.repo)
                            .arg(res.releases.size())
                            .arg(src));

        // 若链接直接指向单个文件，自动定位并下载
        if (parsed.directDownload.isValid()) {
            for (const auto& r : res.releases) {
                for (const auto& a : r.assets) {
                    if (a.name == parsed.directDownload.fileName()) {
                        startDownload(a, parsed.owner, parsed.repo);
                        return;
                    }
                }
            }
        }
    });
}

void MainWindow::fillReleases(const QList<Release>& releases)
{
    m_releases = releases;
    m_tree->clear();
    for (int i = 0; i < releases.size(); ++i) {
        const auto& r = releases.at(i);
        auto* item = new QTreeWidgetItem(m_tree);
        QString title = r.tag;
        if (!r.title.isEmpty() && r.title != r.tag)
            title += QStringLiteral("  ") + r.title;
        if (r.prerelease)
            title += QStringLiteral("  [预发布]");
        item->setText(0, title);
        item->setText(1, QStringLiteral("%1 项").arg(r.assets.size()));
        item->setData(0, Qt::UserRole, QStringLiteral("release"));
        item->setData(0, Qt::UserRole + 1, i);   // 指向 m_releases 下标
        if (r.assets.isEmpty()) {
            auto* ph = new QTreeWidgetItem(item);
            ph->setText(0, QStringLiteral("（该 Release 无资产）"));
            ph->setDisabled(true);
        } else {
            auto* ph = new QTreeWidgetItem(item);
            ph->setText(0, QStringLiteral("展开以查看 %1 个资产…").arg(r.assets.size()));
        }
        item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    }
    if (m_tree->topLevelItemCount() > 0)
        m_tree->topLevelItem(0)->setExpanded(true);
}

void MainWindow::expandRelease(QTreeWidgetItem* item)
{
    const int idx = item->data(0, Qt::UserRole + 1).toInt();
    if (idx < 0 || idx >= m_releases.size())
        return;
    // 已填充过就跳过（避免重复）
    if (item->data(0, Qt::UserRole + 3).toBool())
        return;
    item->setData(0, Qt::UserRole + 3, true);

    const auto ranked = rankAssets(m_releases.at(idx).assets);
    item->takeChildren();
    for (int k = 0; k < ranked.size(); ++k) {
        const auto& ra = ranked.at(k);
        auto* child = new QTreeWidgetItem(item);
        QString label = ra.asset.name;
        if (ra.tag == AssetTag::NonInstaller && !ra.badge.isEmpty())
            label = QStringLiteral("  ") + ra.asset.name + QStringLiteral("    [非安装包]");
        else if (ra.badge == QStringLiteral("推荐本机"))
            label = QStringLiteral("★ ") + ra.asset.name + QStringLiteral("    [推荐本机]");
        else if (ra.badge == QStringLiteral("通用"))
            label = QStringLiteral("  ") + ra.asset.name + QStringLiteral("    [通用]");
        child->setText(0, label);
        child->setText(1, humanSize(ra.asset.size));
        child->setData(0, Qt::UserRole, QStringLiteral("asset"));
        child->setData(0, Qt::UserRole + 1, idx);   // release 下标
        child->setData(0, Qt::UserRole + 2, k);      // ranked 下标

        // 推荐项高亮
        if (ra.tag == AssetTag::Recommended) {
            QFont f = child->font(0);
            f.setBold(true);
            child->setFont(0, f);
            child->setForeground(0, QBrush(QColor(70, 150, 250)));
        } else if (ra.tag == AssetTag::NonInstaller) {
            child->setForeground(0, QBrush(QColor(140, 140, 145)));
        }
    }
}

void MainWindow::startDownload(const Asset& asset, const QString& owner, const QString& repo)
{
    Q_UNUSED(owner)
    Q_UNUSED(repo)
    m_progressBox->setVisible(true);
    m_progressLabel->setText(QStringLiteral("正在准备：%1").arg(asset.name));
    m_progressBar->setValue(0);
    m_engine->start(asset, downloadDir(), asset.digest);
}

void MainWindow::onDownloadStatus(const DownloadStatus& st)
{
    m_progressBox->setVisible(true);
    if (st.state == DownloadStatus::Probing) {
        m_progressLabel->setText(QStringLiteral("正在探测最快镜像源…"));
        m_progressBar->setRange(0, 0);
        return;
    }
    m_progressBar->setRange(0, 100);
    if (st.total > 0) {
        const int pct = int(st.received * 100 / st.total);
        m_progressBar->setValue(pct);
        QString line = QStringLiteral("%1%  ·  %2 / %3")
                           .arg(pct).arg(humanSize(st.received), humanSize(st.total));
        if (st.speedBps > 0)
            line += QStringLiteral("  ·  %1").arg(humanSpeed(st.speedBps));
        if (!st.sourceLabel.isEmpty())
            line += QStringLiteral("  ·  源：%1").arg(st.sourceLabel);
        if (st.resumed)
            line += QStringLiteral("  ·  续传");
        m_progressLabel->setText(line);
    } else {
        m_progressBar->setRange(0, 0);
        m_progressLabel->setText(QStringLiteral("下载中… 源：%1").arg(st.sourceLabel));
    }
}

void MainWindow::onDownloadFinished(const QString& path, bool ok, const QString& error)
{
    if (ok) {
        m_progressBar->setRange(0, 100);
        m_progressBar->setValue(100);
        m_progressLabel->setText(QStringLiteral("下载完成：%1").arg(QFileInfo(path).fileName()));
        QApplication::beep();
    } else {
        m_progressBar->setRange(0, 100);
        m_progressBar->setValue(0);
        m_progressLabel->setText(QStringLiteral("下载失败：") + error);
    }
}

QString MainWindow::downloadDir() const
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const QString dir = base + QStringLiteral("/GhReleaseBoost");
    QDir().mkpath(dir);
    return dir;
}

QString MainWindow::resolveMirrorPrefix() const
{
    QSettings s;
    return s.value(QStringLiteral("mirror"), QString()).toString();
}

void MainWindow::openSettings()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("设置"));
    auto* form = new QFormLayout(&dlg);

    auto* tokenEdit = new QLineEdit(m_repo->token());
    tokenEdit->setPlaceholderText(QStringLiteral("可选，用于提高 API 额度（仅保存在本机）"));
    form->addRow(QStringLiteral("GitHub Token"), tokenEdit);

    auto* themeCombo = new QComboBox;
    themeCombo->addItems({QStringLiteral("跟随系统"), QStringLiteral("浅色"), QStringLiteral("深色")});
    QSettings s;
    themeCombo->setCurrentIndex(s.value(QStringLiteral("themeMode"), 0).toInt());
    form->addRow(QStringLiteral("主题"), themeCombo);

    form->addRow(new QLabel(QStringLiteral("下载目录：\n") + downloadDir()));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() == QDialog::Accepted) {
        m_repo->setToken(tokenEdit->text().trimmed());
        QSettings s2;
        s2.setValue(QStringLiteral("token"), tokenEdit->text().trimmed());
        s2.setValue(QStringLiteral("themeMode"), themeCombo->currentIndex());
        applyTheme();
    }
}

void MainWindow::openDownloads()
{
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("下载管理"));
    dlg.resize(620, 460);
    auto* layout = new QVBoxLayout(&dlg);

    auto* list = new QListWidget;
    layout->addWidget(list, 1);

    auto refresh = [list, this] {
        list->clear();
        QDir dir(downloadDir());
        const auto files = dir.entryInfoList(QDir::Files, QDir::Time);
        for (const auto& fi : files) {
            if (fi.fileName().endsWith(QStringLiteral(".part")))
                continue;
            auto* it = new QListWidgetItem(
                QStringLiteral("%1\n%2  ·  %3")
                    .arg(fi.fileName(), humanSize(fi.size()),
                         fi.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
            it->setData(Qt::UserRole, fi.absoluteFilePath());
            list->addItem(it);
        }
        if (list->count() == 0)
            list->addItem(QStringLiteral("（暂无已下载文件）"));
    };
    refresh();

    auto* btns = new QHBoxLayout;
    auto* openBtn = new QPushButton(QStringLiteral("打开"));
    auto* deleteBtn = new QPushButton(QStringLiteral("删除"));
    auto* clearBtn = new QPushButton(QStringLiteral("清空全部"));
    auto* openDirBtn = new QPushButton(QStringLiteral("打开目录"));
    btns->addWidget(openBtn);
    btns->addWidget(deleteBtn);
    btns->addWidget(clearBtn);
    btns->addStretch();
    btns->addWidget(openDirBtn);
    layout->addLayout(btns);

    connect(openBtn, &QPushButton::clicked, &dlg, [list] {
        if (auto* it = list->currentItem()) {
            const QString path = it->data(Qt::UserRole).toString();
            if (!path.isEmpty())
                QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        }
    });
    connect(deleteBtn, &QPushButton::clicked, &dlg, [list, this] {
        if (auto* it = list->currentItem()) {
            const QString path = it->data(Qt::UserRole).toString();
            if (!path.isEmpty()) {
                QFile::remove(path);
                it->setHidden(true);
            }
        }
    });
    connect(clearBtn, &QPushButton::clicked, &dlg, [this] {
        if (QMessageBox::question(this, QStringLiteral("确认"),
                                  QStringLiteral("清空下载目录中的所有文件？"))
            == QMessageBox::Yes) {
            QDir dir(downloadDir());
            dir.removeRecursively();
            QDir().mkpath(downloadDir());
        }
    });
    connect(openDirBtn, &QPushButton::clicked, &dlg, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(downloadDir()));
    });

    dlg.exec();
    refresh();
}

void MainWindow::checkSelfUpdate()
{
    // 查询自己的仓库
    const RepoInput self = parseRepoInput(QStringLiteral("https://github.com/ZHAOSHANHE33/GhReleaseBoostWin"));
    if (!self.valid())
        return;
    m_repo->query(self.owner, self.repo, true, [this, self](QueryResult res) {
        if (!res.error.isEmpty() && res.releases.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("检查更新"),
                                     QStringLiteral("无法获取更新信息：") + res.error);
            return;
        }
        if (res.releases.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("检查更新"), QStringLiteral("暂无发布的版本。"));
            return;
        }
        const Release latest = res.releases.first();
        if (isNewer(latest.tag, QStringLiteral(APP_VERSION))) {
            if (QMessageBox::question(this, QStringLiteral("检查更新"),
                                      QStringLiteral("发现新版本 %1，是否下载？").arg(latest.tag))
                == QMessageBox::Yes) {
                if (auto best = pickBestAsset(latest.assets))
                    startDownload(*best, self.owner, self.repo);
            }
        } else {
            QMessageBox::information(this, QStringLiteral("检查更新"),
                                     QStringLiteral("当前已是最新版本 %1。").arg(QStringLiteral(APP_VERSION)));
        }
    });
}

void MainWindow::handleSharedLink(const QString& link)
{
    m_input->setText(link);
    QTimer::singleShot(200, this, &MainWindow::doQuery);
}

} // namespace gb
