// SPDX-FileCopyrightText: 2026 The Satorino authors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "controllers/badges/HiddenBadges.hpp"

#include <QDialog>
#include <QVector>

class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace chatterino {

/// Lets the user hide badges of single users.
class HiddenBadgesDialog final : public QDialog
{
public:
    explicit HiddenBadgesDialog(QWidget *parent = nullptr);

    void accept() override;

private:
    void addUser();
    void removeUser();
    /// Shows what's hidden for the selected user
    void showCurrentUser();
    void updateBadges();
    void buildBadges();
    QTreeWidgetItem *addBadge(QTreeWidgetItem *parent, const QString &name,
                              const QString &key);

    QVector<satorino::HiddenBadges> users_;

    QLineEdit *name_;
    QPushButton *add_;
    QListWidget *list_;
    QPushButton *remove_;
    QTreeWidget *badges_;
};

}  // namespace chatterino
