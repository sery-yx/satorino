// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#pragma once

#include "messages/MessageElement.hpp"

#include <QImage>
#include <QPixmap>
#include <QRectF>

namespace chatterino {

namespace moddex {

/// The part of a square badge without the faint border around the artwork.
/// It has the same center as the image.
QRectF artworkRect(const QImage &image);

}  // namespace moddex

/// Draws the artwork as large as other badges. Moddex images have a border
/// that's nearly invisible in chat, on some badges it's a fifth of the width.
class ModdexBadgeElement final : public BadgeElement
{
public:
    explicit ModdexBadgeElement(const EmotePtr &data);

    void addToContainer(MessageLayoutContainer &container,
                        const MessageLayoutContext &ctx) override;

    QRectF artworkRect(const QPixmap &pixmap);

protected:
    MessageLayoutElement *makeImageLayoutElement(const ImagePtr &image,
                                                 QSizeF size) override;

private:
    // Measured once per image size, so animated badges don't wobble
    QSize measuredSize_;
    QRectF artwork_;
};

}  // namespace chatterino
