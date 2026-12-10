#pragma once

#include "DcGitConfig.h"

#include <QDialog>
#include <string>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;

namespace dcgit::qt6 {

class SettingsDialog : public QDialog {
public:
    SettingsDialog(
        DcGitConfig& config,
        const std::string& configFilePath,
        const std::string& helperBinaryPath,
        QWidget* parent = nullptr);

private:
    void populateFieldsFromConfig();
    void applyFieldsToConfig();
    void refreshIntegrationUiState();
    void onAutoDetectClicked();
    void onAddRepositoryClicked();
    void onRemoveRepositoryClicked();
    void onApplyIntegrationClicked();
    void onUninstallBridgeClicked();
    void onAccepted();

    DcGitConfig& config_;
    std::string configFilePath_;
    std::string helperBinaryPath_;

    QComboBox* diffCombo_ = nullptr;
    QComboBox* mergeCombo_ = nullptr;
    QComboBox* logCombo_ = nullptr;
    QComboBox* graphCombo_ = nullptr;
    QComboBox* commitCombo_ = nullptr;
    QComboBox* blameCombo_ = nullptr;
    QComboBox* terminalCombo_ = nullptr;
    QListWidget* repoList_ = nullptr;

    QComboBox* menuModeCombo_ = nullptr;
    QCheckBox* emblemsCheck_ = nullptr;
    QLabel* integrationStatusLabel_ = nullptr;
    QPushButton* uninstallBridgeBtn_ = nullptr;
};

} // namespace dcgit::qt6
