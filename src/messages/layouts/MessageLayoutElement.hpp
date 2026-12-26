// SPDX-FileCopyrightText: 2018 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#pragma once

#include "common/FlagsEnum.hpp"
#include "controllers/highlights/HighlightMatch.hpp"
#include "messages/Link.hpp"
#include "messages/MessageColor.hpp"
#include "providers/cyextv/CyexTvModifiers.hpp"

#include <pajlada/signals/signalholder.hpp>
#include <QFont>
#include <QFontMetricsF>
#include <QPen>
#include <QPixmap>
#include <QPoint>
#include <QRect>
#include <QRegion>
#include <QString>

#include <climits>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class QPainter;

namespace chatterino {
class MessageElement;
class Image;
class Paint;
using ImagePtr = std::shared_ptr<Image>;
enum class FontStyle : uint8_t;
enum class MessageElementFlag : int64_t;
struct MessageColors;

/// A HighlightMatch clipped to one layout element. `match.start` and
/// `match.length` are relative to the element's text.
struct FragmentHighlight {
    HighlightMatch match;

    /// The match continues in the previous/next element on the same line, so
    /// the marker is drawn without a rounded edge on that side
    bool connectsBefore = false;
    bool connectsAfter = false;
};

class MessageLayoutElement
{
public:
    MessageLayoutElement(MessageElement &creator_, QSizeF size);
    virtual ~MessageLayoutElement();

    MessageLayoutElement(const MessageLayoutElement &) = delete;
    MessageLayoutElement &operator=(const MessageLayoutElement &) = delete;

    MessageLayoutElement(MessageLayoutElement &&) = delete;
    MessageLayoutElement &operator=(MessageLayoutElement &&) = delete;

    bool reversedNeutral = false;

    const QRectF &getRect() const;
    MessageElement &getCreator() const;
    void setPosition(QPointF point);
    bool hasTrailingSpace() const;
    size_t getLine() const;
    void setLine(size_t line);

    MessageLayoutElement *setTrailingSpace(bool value);

    MessageLayoutElement *setLink(const Link &link);

    MessageLayoutElement *setText(const QString &text_);

    virtual void addCopyTextToString(QString &str, uint32_t from = 0,
                                     uint32_t to = UINT32_MAX) const = 0;
    virtual size_t getSelectionIndexCount() const = 0;
    virtual void paint(QPainter &painter,
                       const MessageColors &messageColors) = 0;

    virtual QRegion paintAnimated(QPainter &painter, qreal yOffset) = 0;
    virtual int getMouseOverIndex(QPointF abs) const = 0;
    virtual qreal getXFromIndex(size_t index) = 0;

    Link getLink() const;
    const QString &getText() const;
    FlagsEnum<MessageElementFlag> getFlags() const;

    int getWordId() const;
    void setWordId(int wordId);

    /// Called when this element and its neighbour end up on different lines,
    /// so markers don't try to connect across the line break
    virtual void clearFragmentHighlightContinuity(bool before, bool after);

    /// Tooltip for the marked text under `point`, empty if there's none
    virtual QString getFragmentTooltip(QPointF point) const;

protected:
    bool trailingSpace = true;

private:
    QString text_;
    QRectF rect_;
    std::optional<Link> link_;
    MessageElement &creator_;

    size_t line_{};

    int wordId_ = -1;
};

class ImageLayoutElement : public MessageLayoutElement
{
public:
    ImageLayoutElement(MessageElement &creator, ImagePtr image, QSizeF size);

protected:
    void addCopyTextToString(QString &str, uint32_t from = 0,
                             uint32_t to = UINT32_MAX) const override;
    size_t getSelectionIndexCount() const override;
    void paint(QPainter &painter, const MessageColors &messageColors) override;
    QRegion paintAnimated(QPainter &painter, qreal yOffset) override;
    int getMouseOverIndex(QPointF abs) const override;
    qreal getXFromIndex(size_t index) override;

    ImagePtr image_;
};

class LayeredImageLayoutElement : public MessageLayoutElement
{
public:
    LayeredImageLayoutElement(
        MessageElement &creator, std::vector<ImagePtr> images,
        std::vector<QSizeF> sizes, QSizeF largestSize,
        uint32_t modifierFlags = 0,
        std::vector<cyextv::Modifiers> layerModifiers = {});

    bool removesPreviousSpace() const;

protected:
    void addCopyTextToString(QString &str, uint32_t from = 0,
                             uint32_t to = UINT32_MAX) const override;
    size_t getSelectionIndexCount() const override;
    void paint(QPainter &painter, const MessageColors &messageColors) override;
    QRegion paintAnimated(QPainter &painter, qreal yOffset) override;
    int getMouseOverIndex(QPointF abs) const override;
    qreal getXFromIndex(size_t index) override;

private:
    bool needsAnimatedPaint() const;
    /// Whether the layer has to be drawn again for every frame
    bool isLayerAnimated(size_t index) const;
    QRegion paintModified(QPainter &painter, qreal yOffset);

    std::vector<ImagePtr> images_;
    std::vector<QSizeF> sizes_;
    QSizeF contentSize_;
    uint32_t modifierFlags_ = 0;
    /// The cyex.tv modifiers of each image
    std::vector<cyextv::Modifiers> layerModifiers_;
};

class ImageWithBackgroundLayoutElement : public ImageLayoutElement
{
public:
    ImageWithBackgroundLayoutElement(MessageElement &creator, ImagePtr image,
                                     QSizeF size, QColor color);

protected:
    void paint(QPainter &painter, const MessageColors &messageColors) override;

private:
    QColor color_;
};

class ImageWithCircleBackgroundLayoutElement : public ImageLayoutElement
{
public:
    ImageWithCircleBackgroundLayoutElement(MessageElement &creator,
                                           ImagePtr image,
                                           const QSize &imageSize, QColor color,
                                           int padding);

protected:
    void paint(QPainter &painter, const MessageColors &messageColors) override;

private:
    const QColor color_;
    const QSize imageSize_;
    const int padding_;
};

class TextLayoutElement : public MessageLayoutElement
{
public:
    TextLayoutElement(MessageElement &creator_, QString &text, QSizeF size,
                      QColor color_, FontStyle style_,
                      MessageColor::Type messageColor, float scale_,
                      float dpr = 1.0F);

    void setFragmentHighlights(std::vector<FragmentHighlight> highlights);
    void clearFragmentHighlightContinuity(bool before, bool after) override;
    QString getFragmentTooltip(QPointF point) const override;

    /// Draws the text with `font`. The size and the baseline still have to
    /// come from the normal font, so that lines keep their height.
    void setNameFont(QFont font);

protected:
    void addCopyTextToString(QString &str, uint32_t from = 0,
                             uint32_t to = UINT32_MAX) const override;
    size_t getSelectionIndexCount() const override;
    void paint(QPainter &painter, const MessageColors &messageColors) override;
    QRegion paintAnimated(QPainter &painter, qreal yOffset) override;
    int getMouseOverIndex(QPointF abs) const override;
    qreal getXFromIndex(size_t index) override;

    QColor color_;
    FontStyle style_;
    // 7tv: this is used to check for system messages - it doesn't take extra
    // space (fits in the padding of `style_`)
    MessageColor::Type messageColor_;
    float scale_;
    float dpr_ = 1.0F;  // for 7tv paints

private:
    QFont font() const;
    QFontMetricsF fontMetrics() const;
    /// The baseline relative to the top, if there's a name font
    std::optional<qreal> nameFontBaseline() const;
    /// @param topLeft Set to where the result has to be drawn
    QPixmap paintedName(const Paint &paint, QPointF &topLeft);

    std::unique_ptr<QFont> nameFont_;

    /// Rect covering characters [from, to) of this element's text
    QRectF fragmentRect(qsizetype from, qsizetype to) const;
    void paintFragmentHighlights(QPainter &painter, bool foreground) const;

    // only allocated for elements that have marked text
    std::unique_ptr<std::vector<FragmentHighlight>> fragmentHighlights_;
};

class TextIconLayoutElement : public MessageLayoutElement
{
public:
    TextIconLayoutElement(MessageElement &creator_, const QString &line1,
                          const QString &line2, float scale, QSizeF size);

protected:
    void addCopyTextToString(QString &str, uint32_t from = 0,
                             uint32_t to = UINT32_MAX) const override;
    size_t getSelectionIndexCount() const override;
    void paint(QPainter &painter, const MessageColors &messageColors) override;
    QRegion paintAnimated(QPainter &painter, qreal yOffset) override;
    int getMouseOverIndex(QPointF abs) const override;
    qreal getXFromIndex(size_t index) override;

private:
    float scale;
    QString line1;
    QString line2;
};

class ReplyCurveLayoutElement : public MessageLayoutElement
{
public:
    ReplyCurveLayoutElement(MessageElement &creator, qreal width,
                            float thickness, float radius, float neededMargin);

protected:
    void paint(QPainter &painter, const MessageColors &messageColors) override;
    QRegion paintAnimated(QPainter &painter, qreal yOffset) override;
    int getMouseOverIndex(QPointF abs) const override;
    qreal getXFromIndex(size_t index) override;
    void addCopyTextToString(QString &str, uint32_t from = 0,
                             uint32_t to = UINT32_MAX) const override;
    size_t getSelectionIndexCount() const override;

private:
    const QPen pen_;
    const float radius_;
    const float neededMargin_;
};

}  // namespace chatterino
