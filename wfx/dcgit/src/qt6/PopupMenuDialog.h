#pragma once

#include "MenuModel.h"

#include <QDialog>
#include <string>
#include <vector>

class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace dcgit::qt6 {

class PopupMenuDialog : public QDialog {
public:
    PopupMenuDialog(
        const std::string& headerTitle,
        const std::vector<MenuNode>& menuNodes,
        QWidget* parent = nullptr);

    std::string selectedActionId() const { return selectedActionId_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void populateTree(const std::vector<MenuNode>& menuNodes);
    void applyFilter(const QString& filterText);
    void activateItem(QTreeWidgetItem* item);
    void moveSelection(int delta);

    QLineEdit* filterEdit_ = nullptr;
    QTreeWidget* treeWidget_ = nullptr;
    std::string selectedActionId_;
};

} // namespace dcgit::qt6
