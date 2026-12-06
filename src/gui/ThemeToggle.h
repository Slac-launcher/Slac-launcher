#pragma once
#include <QAbstractButton>
#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPaintEvent>
#include <QRegion>
#include <QVariantAnimation>
#include <QtMath>
#include <functional>
#include <vector>
#include "Theme.h"

class ThemeToggle : public QAbstractButton {
public:
    explicit ThemeToggle(QWidget* parent = nullptr) : QAbstractButton(parent) {
        setFixedSize(44, 44);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        progress_ = g_lightTheme ? 1.0 : 0.0;
        anim_ = new QVariantAnimation(this);
        anim_->setDuration(700);
        anim_->setEasingCurve(QEasingCurve::OutBack);
        connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            progress_ = v.toReal();
            update();
        });
    }

    void animateTo(bool moon) {
        anim_->stop();
        anim_->setStartValue(progress_);
        anim_->setEndValue(moon ? 1.0 : 0.0);
        anim_->start();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (underMouse()) {
            p.setPen(Qt::NoPen);
            p.setBrush(g_lightTheme ? QColor(0, 0, 0, 14) : QColor(255, 255, 255, 14));
            p.drawRoundedRect(QRectF(rect()), 10, 10);
        }

        const qreal t = progress_;
        const qreal tc = qBound(0.0, t, 1.0);
        const QColor sun("#f5b83d");
        const QColor moon = g_lightTheme ? QColor("#6a4cff") : QColor("#b9adff");
        const QColor col = QColor::fromRgbF(sun.redF() + (moon.redF() - sun.redF()) * tc,
                                            sun.greenF() + (moon.greenF() - sun.greenF()) * tc,
                                            sun.blueF() + (moon.blueF() - sun.blueF()) * tc);

        p.translate(width() / 2.0, height() / 2.0);
        p.rotate(t * 180.0);
        const qreal pop = 1.0 - 0.18 * qSin(M_PI * tc);
        p.scale(pop, pop);

        const qreal core = 6.0 + 3.0 * t;
        const qreal rays = qBound(0.0, 1.0 - t * 1.7, 1.0);
        if (rays > 0) {
            QPen pen(col, 2.0, Qt::SolidLine, Qt::RoundCap);
            p.setPen(pen);
            for (int i = 0; i < 8; i++) {
                const qreal a = i * M_PI / 4;
                const qreal r0 = core + 3.0;
                const qreal r1 = r0 + 4.0 * rays;
                p.drawLine(QPointF(qCos(a) * r0, qSin(a) * r0), QPointF(qCos(a) * r1, qSin(a) * r1));
            }
        }

        QPainterPath body;
        body.addEllipse(QPointF(0, 0), core, core);
        const qreal off = 20.0 - 11.5 * t;
        const qreal cut = 7.0 * qBound(0.0, t, 1.2);
        if (cut > 0.1) {
            QPainterPath bite;
            bite.addEllipse(QPointF(off * 0.62, -off * 0.62), cut, cut);
            body = body.subtracted(bite);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawPath(body);
    }

private:
    QVariantAnimation* anim_ = nullptr;
    qreal progress_ = 0;
};

class RippleOverlay : public QWidget {
public:
    RippleOverlay(QWidget* window, const QPixmap& oldPix, const QPixmap& newPix, QPoint center)
        : QWidget(window), old_(oldPix), new_(newPix), center_(center) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAttribute(Qt::WA_NoSystemBackground);
        setGeometry(window->rect());
        show();
        raise();
    }
    void setRadius(qreal r, qreal maxR) {
        const qreal prev = r_;
        r_ = r;
        maxR_ = maxR;
        const int reach = int(qMax(prev, r) + 20);
        update(QRect(center_ - QPoint(reach, reach), QSize(2 * reach, 2 * reach)).intersected(rect()));
    }

protected:
    void paintEvent(QPaintEvent* e) override {
        QPainter p(this);
        p.setClipRect(e->rect());
        p.drawPixmap(0, 0, old_);
        if (r_ <= 0.5) return;
        const int ri = int(r_);
        p.setClipRegion(QRegion(QRect(center_ - QPoint(ri, ri), QSize(2 * ri, 2 * ri)), QRegion::Ellipse)
                             .intersected(e->rect()));
        p.drawPixmap(0, 0, new_);
        p.setClipRect(e->rect());

        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(Qt::NoBrush);
        const qreal fade = 1.0 - qBound(0.0, r_ / qMax<qreal>(maxR_, 1), 1.0);
        auto ring = [&](qreal r, qreal w, int alpha, const QColor& c) {
            if (r <= 0 || alpha <= 0) return;
            QColor col = c;
            col.setAlpha(alpha);
            p.setPen(QPen(col, w));
            p.drawEllipse(QPointF(center_), r, r);
        };
        const QColor accent(124, 92, 255), white(255, 255, 255);
        ring(r_ - 7, 12.0, int(28 * fade), white);
        ring(r_, 3.0, int(210 * fade), accent);
        ring(r_ + 12, 1.5, int(120 * fade), accent);
        ring(r_ * 0.8, 2.0, int(90 * fade), accent);
        ring(r_ * 0.58, 1.5, int(55 * fade), accent);
        ring(r_ * 0.36, 1.0, int(30 * fade), accent);
    }

private:
    QPixmap old_, new_;
    QPoint center_;
    qreal r_ = 0;
    qreal maxR_ = 1;
};

inline bool& themeTransitionRunning() {
    static bool running = false;
    return running;
}

inline void switchThemeAnimated(QPoint globalCenter, QWidget* live, const std::function<void()>& onSwitched) {
    if (themeTransitionRunning()) return;
    themeTransitionRunning() = true;

    struct Shot {
        QPointer<QWidget> w;
        QPixmap old;
        QPoint c;
    };
    std::vector<Shot> shots;
    qreal maxR = 0;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (!w->isVisible() || w->isMinimized()) continue;
        const Qt::WindowType type = w->windowType();
        if (type != Qt::Window && type != Qt::Dialog) continue;
        const QPoint c = w->mapFromGlobal(globalCenter);
        for (const QPoint corner : {w->rect().topLeft(), w->rect().topRight(), w->rect().bottomLeft(),
                                    w->rect().bottomRight()})
            maxR = qMax(maxR, QLineF(c, corner).length());
        shots.push_back({w, w->grab(), c});
    }

    g_lightTheme = !g_lightTheme;
    applyTheme();
    if (onSwitched) onSwitched();

    std::vector<QPointer<RippleOverlay>> overlays;
    for (auto& s : shots) {
        if (!s.w) continue;
        auto* o = new RippleOverlay(s.w, s.old, s.w->grab(), s.c);
        if (live && live->window() == s.w)
            o->setMask(QRegion(o->rect()).subtracted(QRect(live->mapTo(s.w, QPoint(0, 0)), live->size())));
        overlays.emplace_back(o);
    }

    auto* anim = new QVariantAnimation(qApp);
    anim->setDuration(int(qBound(650.0, 450 + maxR * 0.35, 1100.0)));
    anim->setEasingCurve(QEasingCurve::InOutQuad);
    anim->setStartValue(0.0);
    anim->setEndValue(maxR + 30);
    QObject::connect(anim, &QVariantAnimation::valueChanged, anim, [overlays, maxR](const QVariant& v) {
        for (auto& o : overlays)
            if (o) o->setRadius(v.toReal(), maxR);
    });
    QObject::connect(anim, &QVariantAnimation::finished, anim, [overlays] {
        for (auto& o : overlays)
            if (o) o->deleteLater();
        themeTransitionRunning() = false;
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}
