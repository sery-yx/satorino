#pragma once

#include "providers/seventv/paints/PaintDropShadow.hpp"

#include <QBrush>
#include <QFont>

#include <optional>
#include <vector>

namespace chatterino {

class Paint
{
public:
    virtual QBrush asBrush(QColor userColor, QRectF drawingRect) const = 0;
    virtual const std::vector<PaintDropShadow> &getDropShadows() const = 0;
    virtual bool animated() const = 0;
    /// satorino: false while an image is still missing. Asking starts loading.
    virtual bool ready() const
    {
        return true;
    }

    /// @param margin Space around the text that it can extend into. The result
    ///               is larger than `size` by this on all sides.
    /// @param baseline Where to put the baseline, relative to the top of the
    ///                 text
    QPixmap getPixmap(const QString &text, const QFont &font, QColor userColor,
                      QSizeF size, float scale, float dpr,
                      bool centerVertically = false, qreal margin = 0,
                      std::optional<qreal> baseline = {}) const;

    Paint(QString id, QString name = {})
        : id(std::move(id))
        , name(std::move(name))
    {
    }
    virtual ~Paint() = default;

    Paint(const Paint &) = default;
    Paint(Paint &&) = delete;
    Paint &operator=(const Paint &) = default;
    Paint &operator=(Paint &&) = delete;

    QString id;
    QString name;

protected:
    static QColor overlayColors(QColor background, QColor foreground);
    static qreal offsetRepeatingStopPosition(qreal position,
                                             const QGradientStops &stops);
};

}  // namespace chatterino
