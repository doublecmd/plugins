#include "PopupMenuDialog.h"

#include <QEvent>
#include <QFrame>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace dcgit::qt6 {

namespace {

bool filterTreeRecursive(QTreeWidgetItem* item, const QString& needle) {
    bool selfMatch = needle.isEmpty() || item->text(0).contains(needle, Qt::CaseInsensitive);
    bool anyChildMatch = false;
    for (int i = 0; i < item->childCount(); ++i) {
        if (filterTreeRecursive(item->child(i), needle)) {
            anyChildMatch = true;
        }
    }

    bool isSeparator = item->data(0, Qt::UserRole + 1).toBool();
    if (isSeparator) {
        item->setHidden(!needle.isEmpty());
        return false;
    }

    bool visible = selfMatch || anyChildMatch;
    item->setHidden(!visible);
    if (!needle.isEmpty() && anyChildMatch) {
        item->setExpanded(true);
    } else if (needle.isEmpty() && item->childCount() > 0) {
        item->setExpanded(false);
    }
    return visible;
}

void collectVisibleSelectableItems(QTreeWidgetItem* item, std::vector<QTreeWidgetItem*>& out) {
    if (item->isHidden()) {
        return;
    }
    bool isSeparator = item->data(0, Qt::UserRole + 1).toBool();
    if (!isSeparator) {
        out.push_back(item);
    }
    if (item->isExpanded()) {
        for (int i = 0; i < item->childCount(); ++i) {
            collectVisibleSelectableItems(item->child(i), out);
        }
    }
}

} // namespace

PopupMenuDialog::PopupMenuDialog(
    const std::string& headerTitle,
    const std::vector<MenuNode>& menuNodes,
    QWidget* parent)
    : QDialog(parent) {
    setWindowTitle("Git Actions");
    resize(420, 480);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(6);

    auto* headerLabel = new QLabel(QString::fromUtf8(headerTitle.c_str()), this);
    QFont boldFont = headerLabel->font();
    boldFont.setBold(true);
    headerLabel->setFont(boldFont);
    layout->addWidget(headerLabel);

    filterEdit_ = new QLineEdit(this);
    filterEdit_->setPlaceholderText("Type to filter Git actions (Esc to close)...");
    filterEdit_->installEventFilter(this);
    layout->addWidget(filterEdit_);

    treeWidget_ = new QTreeWidget(this);
    treeWidget_->setHeaderHidden(true);
    treeWidget_->setColumnCount(1);
    treeWidget_->setAnimated(false);
    treeWidget_->header()->setStretchLastSection(true);
    layout->addWidget(treeWidget_);

    populateTree(menuNodes);

    connect(filterEdit_, &QLineEdit::textChanged, this, &PopupMenuDialog::applyFilter);
    connect(treeWidget_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        activateItem(item);
    });
    connect(treeWidget_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item, int) {
        activateItem(item);
    });

    filterEdit_->setFocus();
}

void PopupMenuDialog::populateTree(const std::vector<MenuNode>& menuNodes) {
    treeWidget_->clear();

    auto buildItem = [&](auto& self, const MenuNode& node, QTreeWidgetItem* parentItem) -> QTreeWidgetItem* {
        QTreeWidgetItem* item = parentItem
            ? new QTreeWidgetItem(parentItem)
            : new QTreeWidgetItem(treeWidget_);

        if (node.isSeparator) {
            item->setText(0, QString::fromUtf8("────────────────────────"));
            item->setFlags(Qt::NoItemFlags);
            item->setData(0, Qt::UserRole + 1, true);
            return item;
        }

        item->setText(0, QString::fromUtf8(node.label.c_str()));
        item->setData(0, Qt::UserRole, QString::fromUtf8(node.actionId.c_str()));
        item->setData(0, Qt::UserRole + 1, false);
        if (!node.iconName.empty()) {
            item->setIcon(0, QIcon::fromTheme(QString::fromUtf8(node.iconName.c_str())));
        }
        for (const auto& child : node.children) {
            self(self, child, item);
        }
        return item;
    };

    QTreeWidgetItem* firstSelectable = nullptr;
    for (const auto& node : menuNodes) {
        QTreeWidgetItem* created = buildItem(buildItem, node, nullptr);
        if (!firstSelectable && !node.isSeparator) {
            firstSelectable = created;
        }
    }
    if (firstSelectable) {
        treeWidget_->setCurrentItem(firstSelectable);
    }
}

void PopupMenuDialog::applyFilter(const QString& filterText) {
    for (int i = 0; i < treeWidget_->topLevelItemCount(); ++i) {
        filterTreeRecursive(treeWidget_->topLevelItem(i), filterText.trimmed());
    }

    std::vector<QTreeWidgetItem*> visible;
    for (int i = 0; i < treeWidget_->topLevelItemCount(); ++i) {
        collectVisibleSelectableItems(treeWidget_->topLevelItem(i), visible);
    }
    for (auto* candidate : visible) {
        if (candidate->childCount() == 0) {
            treeWidget_->setCurrentItem(candidate);
            return;
        }
    }
    if (!visible.empty()) {
        treeWidget_->setCurrentItem(visible.front());
    }
}

void PopupMenuDialog::activateItem(QTreeWidgetItem* item) {
    if (!item) {
        return;
    }
    bool isSeparator = item->data(0, Qt::UserRole + 1).toBool();
    if (isSeparator) {
        return;
    }
    if (item->childCount() > 0) {
        item->setExpanded(!item->isExpanded());
        return;
    }
    std::string id = item->data(0, Qt::UserRole).toString().toUtf8().toStdString();
    if (!id.empty()) {
        selectedActionId_ = id;
        accept();
    }
}

void PopupMenuDialog::moveSelection(int delta) {
    std::vector<QTreeWidgetItem*> visible;
    for (int i = 0; i < treeWidget_->topLevelItemCount(); ++i) {
        collectVisibleSelectableItems(treeWidget_->topLevelItem(i), visible);
    }
    if (visible.empty()) {
        return;
    }
    QTreeWidgetItem* current = treeWidget_->currentItem();
    int currentIdx = 0;
    for (size_t i = 0; i < visible.size(); ++i) {
        if (visible[i] == current) {
            currentIdx = static_cast<int>(i);
            break;
        }
    }
    int nextIdx = std::clamp(currentIdx + delta, 0, static_cast<int>(visible.size()) - 1);
    treeWidget_->setCurrentItem(visible[static_cast<size_t>(nextIdx)]);
}

bool PopupMenuDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == filterEdit_ && event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (keyEvent->key() == Qt::Key_Down) {
            moveSelection(1);
            return true;
        }
        if (keyEvent->key() == Qt::Key_Up) {
            moveSelection(-1);
            return true;
        }
        if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter) {
            activateItem(treeWidget_->currentItem());
            return true;
        }
        if (keyEvent->key() == Qt::Key_Right && treeWidget_->currentItem() &&
            treeWidget_->currentItem()->childCount() > 0) {
            treeWidget_->currentItem()->setExpanded(true);
            return true;
        }
        if (keyEvent->key() == Qt::Key_Left && treeWidget_->currentItem()) {
            if (treeWidget_->currentItem()->isExpanded()) {
                treeWidget_->currentItem()->setExpanded(false);
                return true;
            }
            if (treeWidget_->currentItem()->parent()) {
                treeWidget_->setCurrentItem(treeWidget_->currentItem()->parent());
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

} // namespace dcgit::qt6
