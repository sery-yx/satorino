// SPDX-FileCopyrightText: 2026 seryxx
//
// SPDX-License-Identifier: MIT

#include "providers/cyextv/CyexTvBadgeElement.hpp"

#include "Application.hpp"
#include "messages/Emote.hpp"
#include "providers/cyextv/CyexTv.hpp"

namespace {

using namespace chatterino;

EmotePtr findBadge(const cyextv::PlatformId &user)
{
    const auto *cyexTv = getApp()->getCyexTv();
    return cyexTv ? cyexTv->badge(user) : nullptr;
}

EmotePtr findBadgeOrEmpty(const cyextv::PlatformId &user)
{
    static const auto EMPTY = std::make_shared<const Emote>();
    const auto badge = findBadge(user);
    return badge ? badge : EMPTY;
}

}  // namespace

namespace chatterino {

using namespace Qt::Literals::StringLiterals;

CyexTvBadgeElement::CyexTvBadgeElement(cyextv::PlatformId user)
    : BadgeElement(findBadgeOrEmpty(user), MessageElementFlag::BadgeCyexTv)
    , user_(std::move(user))
{
}

void CyexTvBadgeElement::addToContainer(MessageLayoutContainer &container,
                                        const MessageLayoutContext &ctx)
{
    const auto badge = findBadge(this->user_);
    if (!badge)
    {
        // The old badge has to stay, as it can still be visible in other splits
        return;
    }
    this->emote_ = badge;
    this->setTooltip(badge->tooltip.string);
    BadgeElement::addToContainer(container, ctx);
}

std::unique_ptr<MessageElement> CyexTvBadgeElement::clone() const
{
    auto element = std::make_unique<CyexTvBadgeElement>(this->user_);
    element->cloneFrom(*this);
    return element;
}

QJsonObject CyexTvBadgeElement::toJson() const
{
    auto base = BadgeElement::toJson();
    base["type"_L1] = u"CyexTvBadgeElement"_s;
    return base;
}

}  // namespace chatterino
