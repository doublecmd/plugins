#include "MicroDialogs.h"

#include "GitProcess.h"
#include "SettingsDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <atomic>
#include <thread>

namespace dcgit::qt6 {

namespace {

std::vector<std::string> runFileChecklistDialog(
    const QString& windowTitle,
    const QString& promptText,
    const QString& confirmButtonLabel,
    const std::vector<std::pair<std::string, std::string>>& displayAndRelativeItems,
    QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle(windowTitle);
    dialog.resize(520, 380);

    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(promptText, &dialog);
    label->setWordWrap(true);
    layout->addWidget(label);

    auto* listWidget = new QListWidget(&dialog);
    for (const auto& [displayText, relPath] : displayAndRelativeItems) {
        auto* item = new QListWidgetItem(QString::fromUtf8(displayText.c_str()), listWidget);
        item->setData(Qt::UserRole, QString::fromUtf8(relPath.c_str()));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
    }
    layout->addWidget(listWidget);

    auto* toggleRow = new QHBoxLayout();
    auto* allBtn = new QPushButton("Select All", &dialog);
    auto* noneBtn = new QPushButton("Select None", &dialog);
    QObject::connect(allBtn, &QPushButton::clicked, [&]() {
        for (int i = 0; i < listWidget->count(); ++i) {
            listWidget->item(i)->setCheckState(Qt::Checked);
        }
    });
    QObject::connect(noneBtn, &QPushButton::clicked, [&]() {
        for (int i = 0; i < listWidget->count(); ++i) {
            listWidget->item(i)->setCheckState(Qt::Unchecked);
        }
    });
    toggleRow->addWidget(allBtn);
    toggleRow->addWidget(noneBtn);
    toggleRow->addStretch();
    layout->addLayout(toggleRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    QPushButton* confirmBtn = buttons->addButton(confirmButtonLabel, QDialogButtonBox::AcceptRole);
    QObject::connect(confirmBtn, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    std::vector<std::string> checkedPaths;
    if (dialog.exec() == QDialog::Accepted) {
        for (int i = 0; i < listWidget->count(); ++i) {
            if (listWidget->item(i)->checkState() == Qt::Checked) {
                checkedPaths.push_back(
                    listWidget->item(i)->data(Qt::UserRole).toString().toUtf8().toStdString());
            }
        }
    }
    return checkedPaths;
}

void copyTextToSystemClipboard(const std::string& text) {
    QClipboard* clipboard = QApplication::clipboard();
    if (clipboard) {
        clipboard->setText(QString::fromUtf8(text.c_str()), QClipboard::Clipboard);
        if (clipboard->supportsSelection()) {
            clipboard->setText(QString::fromUtf8(text.c_str()), QClipboard::Selection);
        }
    }
    // Allow Wayland compositor / clipboard manager (e.g. Klipper) to complete wl_data_source transfer
    QEventLoop pump;
    QTimer::singleShot(200, &pump, &QEventLoop::quit);
    pump.exec();
}

} // namespace

void runRevertDialog(const SelectionContext& context, QWidget* parent) {
    auto entries = GitRepo::filterRevertableEntries(context.repo, context.relativePaths);
    if (entries.empty()) {
        QMessageBox::information(parent, "Git Revert", "No modified tracked files to revert.");
        return;
    }

    std::vector<std::pair<std::string, std::string>> items;
    items.reserve(entries.size());
    for (const auto& entry : entries) {
        items.emplace_back(entry.badgeTag() + " " + entry.relativePath, entry.relativePath);
    }

    auto chosen = runFileChecklistDialog(
        "Git Revert (Discard Changes)",
        "Discard uncommitted changes in the selected files? This cannot be undone.",
        "Revert Selected",
        items,
        parent);
    if (chosen.empty()) {
        return;
    }

    ProcessResult res = GitRepo::revertPaths(
        context.repo.worktreeRoot, chosen, context.repo.isInitialCommitPending);
    if (!res.succeeded()) {
        QMessageBox::critical(parent, "Git Revert Failed", QString::fromUtf8(res.standardError.c_str()));
    }
}

void runCleanDialog(const SelectionContext& context, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Git Clean Up (Untracked Files)");
    dialog.resize(520, 400);

    auto* layout = new QVBoxLayout(&dialog);
    auto* warning = new QLabel(
        "Permanently delete the selected untracked files/directories from disk?", &dialog);
    warning->setWordWrap(true);
    layout->addWidget(warning);

    auto* includeIgnoredCheck = new QCheckBox("Also include ignored files (-x)", &dialog);
    layout->addWidget(includeIgnoredCheck);

    auto* listWidget = new QListWidget(&dialog);
    layout->addWidget(listWidget);

    auto reloadPreview = [&]() {
        listWidget->clear();
        std::vector<std::string> relFilter;
        if (!context.selectionTargetsRepoRoot) {
            relFilter = context.relativePaths;
        }
        auto candidates = GitRepo::previewCleanUntracked(
            context.repo.worktreeRoot, relFilter, includeIgnoredCheck->isChecked());
        for (const auto& candidate : candidates) {
            auto* item = new QListWidgetItem(QString::fromUtf8(candidate.c_str()), listWidget);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Checked);
        }
    };

    QObject::connect(includeIgnoredCheck, &QCheckBox::toggled, [&](bool) { reloadPreview(); });
    reloadPreview();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    QPushButton* cleanBtn = buttons->addButton("Delete Untracked", QDialogButtonBox::AcceptRole);
    QObject::connect(cleanBtn, &QPushButton::clicked, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    std::vector<std::string> targets;
    for (int i = 0; i < listWidget->count(); ++i) {
        if (listWidget->item(i)->checkState() == Qt::Checked) {
            targets.push_back(listWidget->item(i)->text().toUtf8().toStdString());
        }
    }
    if (targets.empty()) {
        return;
    }

    ProcessResult res = GitRepo::cleanUntracked(
        context.repo.worktreeRoot, targets, includeIgnoredCheck->isChecked());
    if (!res.succeeded()) {
        QMessageBox::critical(parent, "Git Clean Failed", QString::fromUtf8(res.standardError.c_str()));
    }
}

void runRemoveTrackingDialog(const SelectionContext& context, QWidget* parent) {
    std::vector<std::pair<std::string, std::string>> items;
    for (const auto& rel : context.relativePaths) {
        if (rel != ".") {
            items.emplace_back(rel, rel);
        }
    }
    if (items.empty()) {
        return;
    }

    auto chosen = runFileChecklistDialog(
        "Delete (Keep Local)",
        "Stop tracking the selected paths in Git while keeping the local files on disk (git rm --cached):",
        "Untrack Selected",
        items,
        parent);
    if (chosen.empty()) {
        return;
    }

    ProcessResult res = GitRepo::removeTrackingKeepLocal(context.repo.worktreeRoot, chosen);
    if (!res.succeeded()) {
        QMessageBox::critical(parent, "Untrack Failed", QString::fromUtf8(res.standardError.c_str()));
    }
}

void runSwitchBranchDialog(const SelectionContext& context, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Switch / Checkout or Create Branch");
    dialog.resize(620, 440);

    auto* layout = new QVBoxLayout(&dialog);
    auto* filterEdit = new QLineEdit(&dialog);
    filterEdit->setPlaceholderText("Filter branches or tags...");
    layout->addWidget(filterEdit);

    auto* tree = new QTreeWidget(&dialog);
    tree->setColumnCount(4);
    tree->setHeaderLabels({"Ref", "Type", "Commit", "Subject"});
    tree->setRootIsDecorated(false);
    tree->header()->setStretchLastSection(true);
    layout->addWidget(tree);

    auto refs = GitRepo::listBranchesAndTags(context.repo.worktreeRoot);
    for (const auto& ref : refs) {
        auto* item = new QTreeWidgetItem(tree);
        QString prefix = ref.isCurrent ? "* " : "";
        item->setText(0, prefix + QString::fromUtf8(ref.name.c_str()));
        item->setData(0, Qt::UserRole, QString::fromUtf8(ref.name.c_str()));
        item->setText(1, ref.isTag ? "tag" : (ref.isRemote ? "remote" : "branch"));
        item->setText(2, QString::fromUtf8(ref.shortOid.c_str()));
        item->setText(3, QString::fromUtf8(ref.subject.c_str()));
        if (ref.isCurrent) {
            tree->setCurrentItem(item);
        }
    }
    tree->resizeColumnToContents(0);
    tree->resizeColumnToContents(1);
    tree->resizeColumnToContents(2);

    QObject::connect(filterEdit, &QLineEdit::textChanged, [&](const QString& needle) {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = tree->topLevelItem(i);
            bool match = needle.isEmpty() ||
                         item->text(0).contains(needle, Qt::CaseInsensitive) ||
                         item->text(3).contains(needle, Qt::CaseInsensitive);
            item->setHidden(!match);
        }
    });

    auto* createRow = new QHBoxLayout();
    auto* createCheck = new QCheckBox("Create new branch:", &dialog);
    auto* newBranchEdit = new QLineEdit(&dialog);
    newBranchEdit->setEnabled(false);
    newBranchEdit->setPlaceholderText("new-branch-name");
    QObject::connect(createCheck, &QCheckBox::toggled, newBranchEdit, &QWidget::setEnabled);
    createRow->addWidget(createCheck);
    createRow->addWidget(newBranchEdit);
    layout->addLayout(createRow);

    auto* autoStashCheck = new QCheckBox("Auto-stash uncommitted tracked changes", &dialog);
    layout->addWidget(autoStashCheck);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(tree, &QTreeWidget::itemDoubleClicked, [&](QTreeWidgetItem*, int) {
        dialog.accept();
    });
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    std::string targetBranch;
    bool createNew = createCheck->isChecked();
    if (createNew) {
        targetBranch = newBranchEdit->text().trimmed().toUtf8().toStdString();
    } else if (tree->currentItem()) {
        targetBranch = tree->currentItem()->data(0, Qt::UserRole).toString().toUtf8().toStdString();
        // When checking out origin/foo, strip remote prefix if local foo doesn't exist yet
        if (tree->currentItem()->text(1) == "remote") {
            size_t slashPos = targetBranch.find('/');
            if (slashPos != std::string::npos) {
                std::string localCandidate = targetBranch.substr(slashPos + 1);
                bool existsLocal = false;
                for (const auto& r : refs) {
                    if (!r.isRemote && !r.isTag && r.name == localCandidate) {
                        existsLocal = true;
                        break;
                    }
                }
                if (!existsLocal) {
                    targetBranch = localCandidate;
                }
            }
        }
    }

    if (targetBranch.empty()) {
        return;
    }

    ProcessResult res = GitRepo::switchBranch(
        context.repo.worktreeRoot, targetBranch, createNew, autoStashCheck->isChecked());
    if (!res.succeeded()) {
        QMessageBox::critical(parent, "Switch Branch Failed", QString::fromUtf8(res.standardError.c_str()));
    }
}

void runStashSaveDialog(const SelectionContext& context, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Git Stash Save");
    dialog.resize(440, 170);

    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel("Optional stash description:", &dialog));
    auto* msgEdit = new QLineEdit(&dialog);
    msgEdit->setPlaceholderText("WIP description...");
    layout->addWidget(msgEdit);

    auto* untrackedCheck = new QCheckBox("Include untracked files (--include-untracked)", &dialog);
    layout->addWidget(untrackedCheck);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    ProcessResult res = GitRepo::stashSave(
        context.repo.worktreeRoot,
        msgEdit->text().toUtf8().toStdString(),
        untrackedCheck->isChecked());
    if (!res.succeeded()) {
        QMessageBox::critical(parent, "Stash Save Failed", QString::fromUtf8(res.standardError.c_str()));
    }
}

void runStashListDialog(const SelectionContext& context, const DcGitConfig& config, QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Git Stash List");
    dialog.resize(600, 360);

    auto* layout = new QVBoxLayout(&dialog);
    auto* tree = new QTreeWidget(&dialog);
    tree->setColumnCount(2);
    tree->setHeaderLabels({"Stash", "Description"});
    tree->setRootIsDecorated(false);
    tree->header()->setStretchLastSection(true);
    layout->addWidget(tree);

    auto reloadStashes = [&]() {
        tree->clear();
        auto stashes = GitRepo::listStashes(context.repo.worktreeRoot);
        for (const auto& s : stashes) {
            auto* item = new QTreeWidgetItem(tree);
            item->setText(0, QString::fromUtf8(s.refName.c_str()));
            item->setText(1, QString::fromUtf8(s.description.c_str()));
        }
        if (tree->topLevelItemCount() > 0) {
            tree->setCurrentItem(tree->topLevelItem(0));
        }
        tree->resizeColumnToContents(0);
    };
    reloadStashes();

    auto selectedRef = [&]() -> std::string {
        if (!tree->currentItem()) {
            return {};
        }
        return tree->currentItem()->text(0).toUtf8().toStdString();
    };

    auto* btnRow = new QHBoxLayout();
    auto* popBtn = new QPushButton("Pop", &dialog);
    auto* applyBtn = new QPushButton("Apply", &dialog);
    auto* diffBtn = new QPushButton("Diff...", &dialog);
    auto* dropBtn = new QPushButton("Drop", &dialog);
    auto* closeBtn = new QPushButton("Close", &dialog);

    QObject::connect(popBtn, &QPushButton::clicked, [&]() {
        std::string ref = selectedRef();
        if (ref.empty()) return;
        ProcessResult res = GitRepo::applyOrDropStash(context.repo.worktreeRoot, ref, "pop");
        if (!res.succeeded()) {
            QMessageBox::critical(&dialog, "Stash Pop Failed", QString::fromUtf8(res.standardError.c_str()));
        }
        reloadStashes();
    });
    QObject::connect(applyBtn, &QPushButton::clicked, [&]() {
        std::string ref = selectedRef();
        if (ref.empty()) return;
        ProcessResult res = GitRepo::applyOrDropStash(context.repo.worktreeRoot, ref, "apply");
        if (!res.succeeded()) {
            QMessageBox::critical(&dialog, "Stash Apply Failed", QString::fromUtf8(res.standardError.c_str()));
        } else {
            dialog.accept();
        }
    });
    QObject::connect(diffBtn, &QPushButton::clicked, [&]() {
        std::string ref = selectedRef();
        if (ref.empty()) return;
        std::string err;
        if (!MenuModel::launchStashDiff(context.repo.worktreeRoot, ref, config, &err)) {
            QMessageBox::warning(&dialog, "Stash Diff", QString::fromUtf8(err.c_str()));
        }
    });
    QObject::connect(dropBtn, &QPushButton::clicked, [&]() {
        std::string ref = selectedRef();
        if (ref.empty()) return;
        if (QMessageBox::question(&dialog, "Drop Stash",
                                  QString("Drop %1 permanently?").arg(QString::fromUtf8(ref.c_str()))) != QMessageBox::Yes) {
            return;
        }
        ProcessResult res = GitRepo::applyOrDropStash(context.repo.worktreeRoot, ref, "drop");
        if (!res.succeeded()) {
            QMessageBox::critical(&dialog, "Stash Drop Failed", QString::fromUtf8(res.standardError.c_str()));
        }
        reloadStashes();
    });
    QObject::connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::accept);

    btnRow->addWidget(popBtn);
    btnRow->addWidget(applyBtn);
    btnRow->addWidget(diffBtn);
    btnRow->addWidget(dropBtn);
    btnRow->addStretch();
    btnRow->addWidget(closeBtn);
    layout->addLayout(btnRow);

    dialog.exec();
}

void runStreamingGitDialog(
    const std::string& worktreeRoot,
    const std::string& title,
    const std::vector<std::string>& gitArguments,
    QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QString::fromUtf8(title.c_str()));
    dialog.resize(620, 380);

    auto* layout = new QVBoxLayout(&dialog);
    auto* statusLabel = new QLabel("Running git command...", &dialog);
    layout->addWidget(statusLabel);

    auto* outputEdit = new QPlainTextEdit(&dialog);
    outputEdit->setReadOnly(true);
    outputEdit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    layout->addWidget(outputEdit);

    auto* actionBtn = new QPushButton("Cancel", &dialog);
    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    btnRow->addWidget(actionBtn);
    layout->addLayout(btnRow);

    std::atomic<bool> cancelRequested{false};
    std::atomic<bool> finished{false};

    QObject::connect(actionBtn, &QPushButton::clicked, [&]() {
        if (!finished.load()) {
            cancelRequested.store(true);
            actionBtn->setEnabled(false);
            statusLabel->setText("Cancelling...");
        } else {
            dialog.accept();
        }
    });

    std::thread worker([&]() {
        int code = GitProcess::runGitStreaming(
            worktreeRoot,
            gitArguments,
            [&](const std::string& line) {
                QString qline = QString::fromUtf8(line.c_str());
                QMetaObject::invokeMethod(&dialog, [&dialog, outputEdit, qline]() {
                    if (dialog.isVisible()) {
                        outputEdit->appendPlainText(qline);
                    }
                }, Qt::QueuedConnection);
            },
            &cancelRequested);

        finished.store(true);
        QMetaObject::invokeMethod(&dialog, [&]() {
            actionBtn->setEnabled(true);
            actionBtn->setText("Close");
            if (cancelRequested.load()) {
                statusLabel->setText("Cancelled.");
            } else if (code == 0) {
                statusLabel->setText("Completed successfully (exit code 0).");
            } else {
                statusLabel->setText(QString("Failed (exit code %1).").arg(code));
            }
        }, Qt::QueuedConnection);
    });

    dialog.exec();
    if (!finished.load()) {
        cancelRequested.store(true);
    }
    if (worker.joinable()) {
        worker.join();
    }
}

void dispatchActionAndDialogs(
    const std::string& actionId,
    const SelectionContext& context,
    DcGitConfig& config,
    const std::string& configFilePath,
    const std::string& helperBinaryPath,
    QWidget* parent) {
    ActionResolution res = MenuModel::executeOrRouteAction(actionId, context, config);
    switch (res.kind) {
    case ActionUiKind::Completed:
        break;
    case ActionUiKind::CopyToClipboard:
        copyTextToSystemClipboard(res.clipboardText);
        break;
    case ActionUiKind::ShowMessage:
        QMessageBox::information(parent,
                                 QString::fromUtf8(res.title.c_str()),
                                 QString::fromUtf8(res.message.c_str()));
        break;
    case ActionUiKind::ShowError:
        QMessageBox::critical(parent,
                              QString::fromUtf8(res.title.c_str()),
                              QString::fromUtf8(res.message.c_str()));
        break;
    case ActionUiKind::OpenSettingsDialog: {
        SettingsDialog dlg(config, configFilePath, helperBinaryPath, parent);
        dlg.exec();
        break;
    }
    case ActionUiKind::OpenRevertDialog:
        runRevertDialog(context, parent);
        break;
    case ActionUiKind::OpenCleanDialog:
        runCleanDialog(context, parent);
        break;
    case ActionUiKind::OpenRemoveTrackingDialog:
        runRemoveTrackingDialog(context, parent);
        break;
    case ActionUiKind::OpenSwitchBranchDialog:
        runSwitchBranchDialog(context, parent);
        break;
    case ActionUiKind::OpenStashSaveDialog:
        runStashSaveDialog(context, parent);
        break;
    case ActionUiKind::OpenStashListDialog:
        runStashListDialog(context, config, parent);
        break;
    case ActionUiKind::OpenStreamingGitDialog:
        runStreamingGitDialog(context.repo.worktreeRoot, res.title, res.streamingGitArgs, parent);
        break;
    }
}

} // namespace dcgit::qt6
