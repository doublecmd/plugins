#include "SettingsDialog.h"

#include "BridgeInstaller.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace dcgit::qt6 {

namespace {

QComboBox* createEditablePresetCombo(const std::vector<std::string>& presets, QWidget* parent) {
    auto* combo = new QComboBox(parent);
    combo->setEditable(true);
    combo->setMinimumWidth(360);
    for (const auto& item : presets) {
        combo->addItem(QString::fromUtf8(item.c_str()));
    }
    return combo;
}

} // namespace

SettingsDialog::SettingsDialog(
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    QWidget* parent)
    : QDialog(parent),
      config_(config),
      configFilePath_(configFilePath),
      helperBinaryPath_(helperBinaryPath) {
    setWindowTitle("dcgit Settings");
    resize(650, 520);

    auto* rootLayout = new QVBoxLayout(this);
    auto* tabs = new QTabWidget(this);

    // Tab 1: External Tools
    auto* toolsPage = new QWidget(tabs);
    auto* toolsLayout = new QVBoxLayout(toolsPage);

    ToolPresets presets = DcGitConfig::discoverToolPresets();
    auto* form = new QFormLayout();
    diffCombo_ = createEditablePresetCombo(presets.diffPresets, toolsPage);
    mergeCombo_ = createEditablePresetCombo(presets.mergePresets, toolsPage);
    logCombo_ = createEditablePresetCombo(presets.logPresets, toolsPage);
    graphCombo_ = createEditablePresetCombo(presets.graphPresets, toolsPage);
    commitCombo_ = createEditablePresetCombo(presets.commitPresets, toolsPage);
    blameCombo_ = createEditablePresetCombo(presets.blamePresets, toolsPage);
    terminalCombo_ = createEditablePresetCombo(presets.terminalPresets, toolsPage);

    form->addRow("Diff Tool ({file1}, {file2}):", diffCombo_);
    form->addRow("Merge Tool (git mergetool):", mergeCombo_);
    form->addRow("Log Viewer ({relpath}):", logCombo_);
    form->addRow("Revision Graph:", graphCombo_);
    form->addRow("Commit GUI:", commitCombo_);
    form->addRow("Blame Viewer ({relpath}):", blameCombo_);
    form->addRow("Terminal ({terminal}):", terminalCombo_);
    toolsLayout->addLayout(form);

    auto* hintLabel = new QLabel(
        "Placeholders: {file1}, {file2}, {file}, {relpath}, {repo}, {terminal}", toolsPage);
    hintLabel->setWordWrap(true);
    toolsLayout->addWidget(hintLabel);

    auto* detectRow = new QHBoxLayout();
    auto* autoDetectBtn = new QPushButton("Auto-Detect Installed Tools", toolsPage);
    connect(autoDetectBtn, &QPushButton::clicked, this, &SettingsDialog::onAutoDetectClicked);
    detectRow->addWidget(autoDetectBtn);
    detectRow->addStretch();
    toolsLayout->addLayout(detectRow);
    toolsLayout->addStretch();

    tabs->addTab(toolsPage, "External Tools");

    // Tab 2: Bookmarked Repositories & DC Integration
    auto* reposPage = new QWidget(tabs);
    auto* reposLayout = new QVBoxLayout(reposPage);

    auto* integrationGroup = new QGroupBox("Double Commander Context Menu Mode", reposPage);
    auto* integrationLayout = new QVBoxLayout(integrationGroup);

    menuModeCombo_ = new QComboBox(integrationGroup);
    menuModeCombo_->addItem("Disabled / Manual (Hotkey, Toolbar, or \\\\\\Git\\ only)",
                            static_cast<int>(ContextMenuMode::None));
    menuModeCombo_->addItem("Mode 1: Actions -> Git... (Searchable Popup Window)",
                            static_cast<int>(ContextMenuMode::ActionsPopup));
    menuModeCombo_->addItem("Mode 2: Actions -> Git <Action> (Flat Subitems in Actions Menu)",
                            static_cast<int>(ContextMenuMode::ActionsSubitems));
    menuModeCombo_->addItem("Mode 3: Main Right-Click Menu Nested Submenus (uRabbitVCS Bridge)",
                            static_cast<int>(ContextMenuMode::InlineRabbitVcs));
    integrationLayout->addWidget(menuModeCombo_);

    emblemsCheck_ = new QCheckBox("Enable Git status icon emblems on files and folders (Mode 3)", integrationGroup);
    integrationLayout->addWidget(emblemsCheck_);

    integrationStatusLabel_ = new QLabel(integrationGroup);
    integrationStatusLabel_->setWordWrap(true);
    integrationLayout->addWidget(integrationStatusLabel_);

    auto* integrationButtons = new QHBoxLayout();
    auto* applyModeBtn = new QPushButton("Apply Integration Now", integrationGroup);
    uninstallBridgeBtn_ = new QPushButton("Remove System Bridge (pkexec)", integrationGroup);
    connect(applyModeBtn, &QPushButton::clicked, this, &SettingsDialog::onApplyIntegrationClicked);
    connect(uninstallBridgeBtn_, &QPushButton::clicked, this, &SettingsDialog::onUninstallBridgeClicked);
    connect(menuModeCombo_, &QComboBox::currentIndexChanged, this, [this](int) {
        refreshIntegrationUiState();
    });
    integrationButtons->addWidget(applyModeBtn);
    integrationButtons->addWidget(uninstallBridgeBtn_);
    integrationButtons->addStretch();
    integrationLayout->addLayout(integrationButtons);
    reposLayout->addWidget(integrationGroup);

    auto* repoGroup = new QGroupBox("Bookmarked Repositories (shown in \\\\\\Git\\)", reposPage);
    auto* repoGroupLayout = new QVBoxLayout(repoGroup);
    repoList_ = new QListWidget(repoGroup);
    repoGroupLayout->addWidget(repoList_);

    auto* repoButtons = new QHBoxLayout();
    auto* addRepoBtn = new QPushButton("Add Repository...", repoGroup);
    auto* removeRepoBtn = new QPushButton("Remove Selected", repoGroup);
    connect(addRepoBtn, &QPushButton::clicked, this, &SettingsDialog::onAddRepositoryClicked);
    connect(removeRepoBtn, &QPushButton::clicked, this, &SettingsDialog::onRemoveRepositoryClicked);
    repoButtons->addWidget(addRepoBtn);
    repoButtons->addWidget(removeRepoBtn);
    repoButtons->addStretch();
    repoGroupLayout->addLayout(repoButtons);
    reposLayout->addWidget(repoGroup);

    tabs->addTab(reposPage, "Integration && Repositories");
    rootLayout->addWidget(tabs);

    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttonBox, &QDialogButtonBox::accepted, this, &SettingsDialog::onAccepted);
    connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    rootLayout->addWidget(buttonBox);

    populateFieldsFromConfig();
}

void SettingsDialog::populateFieldsFromConfig() {
    diffCombo_->setCurrentText(QString::fromUtf8(config_.diffTool.c_str()));
    mergeCombo_->setCurrentText(QString::fromUtf8(config_.mergeTool.c_str()));
    logCombo_->setCurrentText(QString::fromUtf8(config_.logTool.c_str()));
    graphCombo_->setCurrentText(QString::fromUtf8(config_.graphTool.c_str()));
    commitCombo_->setCurrentText(QString::fromUtf8(config_.commitTool.c_str()));
    blameCombo_->setCurrentText(QString::fromUtf8(config_.blameTool.c_str()));
    terminalCombo_->setCurrentText(QString::fromUtf8(config_.terminalTool.c_str()));

    int modeIdx = menuModeCombo_->findData(static_cast<int>(config_.contextMenuMode));
    menuModeCombo_->setCurrentIndex(modeIdx >= 0 ? modeIdx : 1);
    emblemsCheck_->setChecked(config_.enableIconEmblems);

    repoList_->clear();
    for (const auto& repoPath : config_.repositories) {
        repoList_->addItem(QString::fromUtf8(repoPath.c_str()));
    }
    refreshIntegrationUiState();
}

void SettingsDialog::applyFieldsToConfig() {
    config_.diffTool = diffCombo_->currentText().trimmed().toUtf8().toStdString();
    config_.mergeTool = mergeCombo_->currentText().trimmed().toUtf8().toStdString();
    config_.logTool = logCombo_->currentText().trimmed().toUtf8().toStdString();
    config_.graphTool = graphCombo_->currentText().trimmed().toUtf8().toStdString();
    config_.commitTool = commitCombo_->currentText().trimmed().toUtf8().toStdString();
    config_.blameTool = blameCombo_->currentText().trimmed().toUtf8().toStdString();
    config_.terminalTool = terminalCombo_->currentText().trimmed().toUtf8().toStdString();

    config_.contextMenuMode = static_cast<ContextMenuMode>(menuModeCombo_->currentData().toInt());
    config_.enableIconEmblems = emblemsCheck_->isChecked();
    config_.helperBinaryPath = helperBinaryPath_;

    config_.repositories.clear();
    for (int row = 0; row < repoList_->count(); ++row) {
        config_.repositories.push_back(repoList_->item(row)->text().toUtf8().toStdString());
    }
}

void SettingsDialog::refreshIntegrationUiState() {
    auto selectedMode = static_cast<ContextMenuMode>(menuModeCombo_->currentData().toInt());
    emblemsCheck_->setEnabled(selectedMode == ContextMenuMode::InlineRabbitVcs);

    BridgeInstallState bridgeState = BridgeInstaller::inspectSystemBridgeState();
    uninstallBridgeBtn_->setEnabled(bridgeState == BridgeInstallState::DcGitBridgeInstalled);

    std::string status = BridgeInstaller::describeCurrentIntegrationStatus(config_, configFilePath_);
    integrationStatusLabel_->setText(QString::fromUtf8(status.c_str()));
}

void SettingsDialog::onAutoDetectClicked() {
    applyFieldsToConfig();
    config_.autoDetectTools(true);
    populateFieldsFromConfig();
}

void SettingsDialog::onAddRepositoryClicked() {
    QString selectedDir = QFileDialog::getExistingDirectory(this, "Select Git Repository");
    if (selectedDir.isEmpty()) {
        return;
    }
    applyFieldsToConfig();
    if (!config_.addRepository(selectedDir.toUtf8().toStdString())) {
        QMessageBox::warning(this, "Not a Git Repository",
                             "The selected directory is not inside a valid Git worktree.");
        return;
    }
    populateFieldsFromConfig();
}

void SettingsDialog::onRemoveRepositoryClicked() {
    QListWidgetItem* current = repoList_->currentItem();
    if (!current) {
        return;
    }
    delete repoList_->takeItem(repoList_->row(current));
}

void SettingsDialog::onApplyIntegrationClicked() {
    applyFieldsToConfig();
    std::string statusMsg;
    bool ok = BridgeInstaller::applyIntegration(config_, configFilePath_, helperBinaryPath_, &statusMsg);
    refreshIntegrationUiState();
    if (ok) {
        QMessageBox::information(this, "Context Menu Integration", QString::fromUtf8(statusMsg.c_str()));
    } else {
        QMessageBox::warning(this, "Context Menu Integration", QString::fromUtf8(statusMsg.c_str()));
    }
}

void SettingsDialog::onUninstallBridgeClicked() {
    std::string statusMsg;
    bool ok = BridgeInstaller::uninstallSystemBridgeWithPkexec(&statusMsg);
    if (ok && config_.contextMenuMode == ContextMenuMode::InlineRabbitVcs) {
        config_.contextMenuMode = ContextMenuMode::None;
        config_.saveToFile(configFilePath_);
        populateFieldsFromConfig();
    } else {
        refreshIntegrationUiState();
    }
    if (ok) {
        QMessageBox::information(this, "System Bridge Removed", QString::fromUtf8(statusMsg.c_str()));
    } else {
        QMessageBox::warning(this, "System Bridge Removal", QString::fromUtf8(statusMsg.c_str()));
    }
}

void SettingsDialog::onAccepted() {
    ContextMenuMode previousMode = config_.contextMenuMode;
    applyFieldsToConfig();
    std::string statusMsg;
    if (config_.contextMenuMode != previousMode ||
        config_.contextMenuMode == ContextMenuMode::InlineRabbitVcs) {
        if (!BridgeInstaller::applyIntegration(config_, configFilePath_, helperBinaryPath_, &statusMsg)) {
            QMessageBox::warning(this, "Integration Error", QString::fromUtf8(statusMsg.c_str()));
            refreshIntegrationUiState();
            return;
        }
    } else {
        std::string errorMsg;
        if (!config_.saveToFile(configFilePath_, &errorMsg)) {
            QMessageBox::critical(this, "Save Failed", QString::fromUtf8(errorMsg.c_str()));
            return;
        }
    }
    accept();
}

} // namespace dcgit::qt6
