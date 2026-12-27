// SPDX-FileCopyrightText: 2026 Satorino contributors
//
// SPDX-License-Identifier: MIT

#include "providers/moddex/ModdexBadgeElement.hpp"

#include "messages/Emote.hpp"
#include "messages/Image.hpp"
#include "messages/layouts/MessageLayoutContainer.hpp"
#include "messages/layouts/MessageLayoutContext.hpp"
#include "messages/layouts/MessageLayoutElement.hpp"

#include <algorithm>

namespace chatterino {
namespace {

// Everything fainter than this counts as border
constexpr int MIN_ALPHA = 200;
// Never remove more than an eighth on each side
constexpr int MAX_INSET_DIVISOR = 8;
// The artwork is enlarged, so pick the image for a slightly larger badge
constexpr float IMAGE_SCALE = 1.25F;

class ModdexBadgeLayoutElement final : public ImageLayoutElement
{
public:
    ModdexBadgeLayoutElement(ModdexBadgeElement &creator, ImagePtr image,
                             QSizeF size)
        : ImageLayoutElement(creator, std::move(image), size)
        , badge_(creator)
    {
    }

protected:
    QRectF sourceRect(const QPixmap &pixmap) const override
    {
        return this->badge_.artworkRect(pixmap);
    }

private:
    ModdexBadgeElement &badge_;
};

}  // namespace

QRectF moddex::artworkRect(const QImage &image)
{
    int left = image.width();
    int top = image.height();
    int right = -1;
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y)
    {
        for (int x = 0; x < image.width(); ++x)
        {
            if (image.pixelColor(x, y).alpha() >= MIN_ALPHA)
            {
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
            }
        }
    }
    if (right < 0)
    {
        return image.rect();
    }

    // The same on every side keeps it centered and square
    const int inset =
        std::min({left, top, image.width() - 1 - right,
                  image.height() - 1 - bottom,
                  std::min(image.width(), image.height()) / MAX_INSET_DIVISOR});
    return image.rect().adjusted(inset, inset, -inset, -inset);
}

ModdexBadgeElement::ModdexBadgeElement(const EmotePtr &data)
    : BadgeElement(data, MessageElementFlag::BadgeModdex)
{
}

void ModdexBadgeElement::addToContainer(MessageLayoutContainer &container,
                                        const MessageLayoutContext &ctx)
{
    if (!this->matchesFlags(ctx.flags))
    {
        return;
    }
    const auto image = this->emote_->images.getImageOrLoaded(
        container.getImageScale() * IMAGE_SCALE);
    if (image->isEmpty())
    {
        return;
    }
    container.addElement(this->makeImageLayoutElement(
        image, image->size() * container.getScale()));
}

QRectF ModdexBadgeElement::artworkRect(const QPixmap &pixmap)
{
    if (this->measuredSize_ != pixmap.size())
    {
        this->measuredSize_ = pixmap.size();
        this->artwork_ = moddex::artworkRect(pixmap.toImage());
    }
    return this->artwork_;
}

MessageLayoutElement *ModdexBadgeElement::makeImageLayoutElement(
    const ImagePtr &image, QSizeF size)
{
    return new ModdexBadgeLayoutElement(*this, image, size);
}

}  // namespace chatterino
