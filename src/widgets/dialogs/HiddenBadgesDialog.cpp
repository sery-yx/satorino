// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#include "widgets/dialogs/HiddenBadgesDialog.hpp"

#include "singletons/Settings.hpp"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>

namespace chatterino {

namespace {

// Empty for the group headers
constexpr int KEY_ROLE = Qt::UserRole;

}  // namespace

HiddenBadgesDialog::HiddenBadgesDialog(QWidget *parent)
    : QDialog(parent)
    , users_(satorino::parseHiddenBadges(getSettings()->satorinoHiddenBadges))
    , name_(new QLineEdit(this))
    , add_(new QPushButton("Add", this))
    , list_(new QListWidget(this))
    , remove_(new QPushButton("Remove", this))
    , badges_(new QTreeWidget(this))
{
    this->setWindowTitle("Hide badges of users");
    this->setMinimumSize(560, 460);

    auto *layout = new QVBoxLayout(this);
    auto *description = new QLabel(
        "Add a username, then check the badges you don't want to see on that "
        "person. Only you see the difference.",
        this);
    description->setWordWrap(true);
    layout->addWidget(description);

    auto *columns = new QHBoxLayout;
    layout->addLayout(columns, 1);

    auto *left = new QVBoxLayout;
    columns->addLayout(left, 1);
    auto *nameRow = new QHBoxLayout;
    this->name_->setPlaceholderText("Username");
    this->name_->setAccessibleName("Username");
    nameRow->addWidget(this->name_, 1);
    nameRow->addWidget(this->add_);
    left->addLayout(nameRow);
    this->list_->setAccessibleName("Users");
    left->addWidget(this->list_, 1);
    left->addWidget(this->remove_);

    this->badges_->setHeaderHidden(true);
    this->badges_->setAccessibleName("Badges to hide");
    columns->addWidget(this->badges_, 1);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, this,
                     &HiddenBadgesDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                     &QDialog::reject);

    // Enter in the username field adds the user instead of closing the dialog.
    const auto allButtons = this->findChildren<QPushButton *>();
    for (auto *button : allButtons)
    {
        button->setAutoDefault(false);
    }
    this->add_->setDefault(true);

    this->buildBadges();
    for (const auto &entry : this->users_)
    {
        this->list_->addItem(entry.user);
    }

    QObject::connect(this->add_, &QPushButton::clicked, this,
                     &HiddenBadgesDialog::addUser);
    QObject::connect(this->remove_, &QPushButton::clicked, this,
                     &HiddenBadgesDialog::removeUser);
    QObject::connect(this->list_, &QListWidget::currentRowChanged, this,
                     &HiddenBadgesDialog::showCurrentUser);
    QObject::connect(this->badges_, &QTreeWidget::itemChanged, this,
                     &HiddenBadgesDialog::updateBadges);

    this->list_->setCurrentRow(this->users_.isEmpty() ? -1 : 0);
    this->showCurrentUser();
    this->name_->setFocus();
}

void HiddenBadgesDialog::accept()
{
    getSettings()->satorinoHiddenBadges =
        satorino::serializeHiddenBadges(this->users_);
    QDialog::accept();
}

void HiddenBadgesDialog::addUser()
{
    const auto user = satorino::badgeUserName(this->name_->text());
    if (user.isEmpty())
    {
        return;
    }

    const auto it =
        std::ranges::find(this->users_, user, &satorino::HiddenBadges::user);
    if (it != this->users_.end())
    {
        this->list_->setCurrentRow(
            static_cast<int>(std::distance(this->users_.begin(), it)));
    }
    else if (this->users_.size() < satorino::MAX_HIDDEN_BADGE_USERS)
    {
        this->users_.push_back({.user = user, .badges = {}});
        this->list_->addItem(user);
        this->list_->setCurrentRow(this->list_->count() - 1);
    }
    else
    {
        return;
    }
    this->name_->clear();
}

void HiddenBadgesDialog::removeUser()
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= this->users_.size())
    {
        return;
    }
    {
        // Rows and users must match before the next user is shown.
        const QSignalBlocker blocker(this->list_);
        this->users_.removeAt(row);
        delete this->list_->takeItem(row);
    }
    this->showCurrentUser();
}

void HiddenBadgesDialog::showCurrentUser()
{
    const auto row = this->list_->currentRow();
    const bool valid = row >= 0 && row < this->users_.size();
    const auto badges = valid ? this->users_[row].badges : QStringList{};
    const bool all = badges.contains(satorino::ALL_BADGES);

    this->add_->setEnabled(this->users_.size() <
                           satorino::MAX_HIDDEN_BADGE_USERS);
    this->remove_->setEnabled(valid);
    this->badges_->setEnabled(valid);

    const QSignalBlocker blocker(this->badges_);
    for (QTreeWidgetItemIterator it(this->badges_); *it != nullptr; ++it)
    {
        const auto key = (*it)->data(0, KEY_ROLE).toString();
        if (key.isEmpty())
        {
            continue;
        }
        (*it)->setCheckState(
            0, badges.contains(key) ? Qt::Checked : Qt::Unchecked);
        if (key != satorino::ALL_BADGES)
        {
            (*it)->setDisabled(all);
        }
    }
}

void HiddenBadgesDialog::updateBadges()
{
    const auto row = this->list_->currentRow();
    if (row < 0 || row >= this->users_.size())
    {
        return;
    }

    // Keep badge types that aren't listed, e.g. from a newer version.
    auto &badges = this->users_[row].badges;
    for (QTreeWidgetItemIterator it(this->badges_); *it != nullptr; ++it)
    {
        const auto key = (*it)->data(0, KEY_ROLE).toString();
        if (key.isEmpty())
        {
            continue;
        }
        badges.removeAll(key);
        if ((*it)->checkState(0) == Qt::Checked)
        {
            badges.push_back(key);
        }
    }
    this->showCurrentUser();
}

void HiddenBadgesDialog::buildBadges()
{
    this->addBadge(nullptr, "All badges", satorino::ALL_BADGES.toString());
    auto *platform = this->addBadge(nullptr, "Twitch, Kick and YouTube", {});
    auto *other = this->addBadge(nullptr, "Extensions and other apps", {});
    for (const auto &type : satorino::badgeTypes())
    {
        auto *item = this->addBadge(type.fromPlatform ? platform : other,
                                    type.name, type.key);
        item->setToolTip(0, type.examples);
    }
    this->badges_->expandAll();
}

QTreeWidgetItem *HiddenBadgesDialog::addBadge(QTreeWidgetItem *parent,
                                              const QString &name,
                                              const QString &key)
{
    auto *item = parent != nullptr ? new QTreeWidgetItem(parent)
                                   : new QTreeWidgetItem(this->badges_);
    item->setText(0, name);
    item->setData(0, KEY_ROLE, key);
    if (key.isEmpty())
    {
        item->setFlags(Qt::ItemIsEnabled);
    }
    else
    {
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                       Qt::ItemIsUserCheckable);
        item->setCheckState(0, Qt::Unchecked);
    }
    return item;
}

}  // namespace chatterino
