#pragma once

#include "Models.h"
#include "DownloadEngine.h"
#include <QMainWindow>
#include <QPointer>

class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QProgressBar;
class QComboBox;

namespace gb
{

class ReleaseRepository;
class DownloadEngine;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void handleSharedLink(const QString& link);   // 从命令行/剪贴板传入

private:
    void buildUi();
    void applyTheme();
    void doQuery();
    void fillReleases(const QList<Release>& releases);
    void expandRelease(QTreeWidgetItem* item);
    void startDownload(const Asset& asset, const QString& owner, const QString& repo);
    void onDownloadStatus(const DownloadStatus& st);
    void onDownloadFinished(const QString& path, bool ok, const QString& error);
    void openSettings();
    void openDownloads();
    void checkSelfUpdate();
    void clearInput();

    QString downloadDir() const;
    QString resolveMirrorPrefix() const;

    // UI
    QLineEdit* m_input = nullptr;
    QPushButton* m_queryBtn = nullptr;
    QPushButton* m_downloadsBtn = nullptr;
    QPushButton* m_settingsBtn = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_hint = nullptr;

    // 下载进度条
    QWidget* m_progressBox = nullptr;
    QLabel* m_progressLabel = nullptr;
    QProgressBar* m_progressBar = nullptr;

    // 逻辑
    ReleaseRepository* m_repo = nullptr;
    DownloadEngine* m_engine = nullptr;
    QString m_currentOwner;
    QString m_currentRepo;
    QList<Release> m_releases;   // 当前展示的 Release（供展开时取资产）
    bool m_darkMode = false;
};

} // namespace gb
