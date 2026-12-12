#pragma once

#include "TactileFrame.h"
#include "TactileGlyphs.h"
#include "../UiStyle.h"

#include <QApplication>
#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEnterEvent>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSpinBox>
#include <QToolButton>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <QVector>
#include <QWheelEvent>

// Keep each existing settings row independent; only the space between its
// caption and editor grows when the dock is widened.
inline QWidget *tactileSettingRow(QWidget *control,bool withUnit=false) {
    auto *row=new QWidget;row->setProperty("tactileSettingRow",true);
    auto *layout=new QHBoxLayout(row);layout->setContentsMargins(0,6,0,6);layout->setSpacing(8);
    auto *label=new QLabel;label->setObjectName(control->objectName()+"Label");label->setBuddy(control);
    layout->addWidget(label);layout->addStretch();layout->addWidget(control,0,Qt::AlignRight|Qt::AlignVCenter);
    if(withUnit) {
        auto *unit=new QLabel;unit->setObjectName(control->objectName()+"Unit");unit->setProperty("tactileUnit",true);
        layout->addWidget(unit);
    }
    return row;
}
inline void tactileSettingCaption(QWidget *control,const QString &text,const QString &unit={}) {
    auto *row=control->parentWidget();
    row->findChild<QLabel *>(control->objectName()+"Label")->setText(text);
    if(auto *units=row->findChild<QLabel *>(control->objectName()+"Unit")) {
        units->setText(unit);
        units->setFixedWidth(qMax(units->fontMetrics().horizontalAdvance("counts/frame"),units->fontMetrics().horizontalAdvance(unit)));
    }
    control->setAccessibleName(unit.isEmpty()?text:text+" ("+unit+")");
}

inline QVBoxLayout *tactileSettingsPanelLayout(QWidget *panel, QSizePolicy::Policy vertical = QSizePolicy::Fixed)
{
    panel->setProperty("tactileSettingsPanel", true);
    panel->setSizePolicy(QSizePolicy::Preferred, vertical);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(16, 8, 16, 8);
    layout->setSpacing(0);
    return layout;
}

inline void addTactileSettingPair(QVBoxLayout *layout, QWidget *left, QWidget *right)
{
    auto *row = new QHBoxLayout;
    row->setSpacing(24);
    row->addWidget(tactileSettingRow(left), 1);
    row->addWidget(tactileSettingRow(right), 1);
    layout->addLayout(row);
}

inline QWidget *tactileOpacityRow(QLabel *caption, QSlider *slider, QLabel *value)
{
    auto *field = new QWidget;
    auto *row = new QHBoxLayout(field);
    row->setContentsMargins(0, 8, 0, 8);
    caption->setBuddy(slider);
    value->setMinimumWidth(40);
    row->addWidget(caption);
    row->addWidget(slider, 1);
    row->addWidget(value);
    return field;
}

inline Qt::Orientation tactileContentOrientation(int width, bool compact)
{
    return !compact && width < 640 ? Qt::Vertical : Qt::Horizontal;
}

inline void translateTactileDisplayMode(QComboBox *mode)
{
    tactileSettingCaption(mode, QCoreApplication::translate("TactileVisualizationWidget", "Display mode"));
    mode->setItemText(0, QCoreApplication::translate("TactileVisualizationWidget", "XYZ axes"));
    mode->setItemText(1, QCoreApplication::translate("TactileVisualizationWidget", "Dot matrix"));
}

inline QToolButton *tactileMinimizeButton(QVBoxLayout *layout, QPushButton *toggle, const QString &name, QLabel *title = nullptr) {
    auto *button=new QToolButton;button->setObjectName(name);
    button->setAutoRaise(true);button->setFixedSize(28,24);button->setCursor(Qt::PointingHandCursor);
    button->setIcon(button->style()->standardIcon(QStyle::SP_TitleBarMinButton));
    auto *row=new QHBoxLayout;row->setContentsMargins(0,0,0,0);
    if (title) row->addWidget(title, 1);
    else row->addStretch();
    row->addWidget(button);
    layout->addLayout(row);
    QObject::connect(button,&QToolButton::clicked,toggle,[toggle]{toggle->setChecked(false);});
    return button;
}

class TactileSwitch final : public QPushButton {
public:
    TactileSwitch() {
        setCheckable(true);setFixedSize(36,24);setCursor(Qt::PointingHandCursor);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto group=isEnabled()?QPalette::Active:QPalette::Disabled;
        QColor track=isChecked()?palette().color(group,QPalette::Highlight):QColor(palette().color(QPalette::Base).lightness()<128?"#454950":"#e7e7e7");
        if(!isEnabled())track.setAlpha(100);
        if(underMouse()&&isEnabled())track=track.darker(106);
        p.setPen(Qt::NoPen);p.setBrush(track);p.drawRoundedRect(QRectF(2,2,32,20),10,10);
        p.setBrush(palette().color(group,QPalette::Base).lightness()>128?Qt::white:palette().color(group,QPalette::Text));
        p.drawEllipse(QRectF(isChecked()?17:5,5,14,14));
        if(hasFocus()){p.setBrush(Qt::NoBrush);p.setPen(QPen(palette().color(group,QPalette::Highlight),1,Qt::DotLine));p.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),12,12);}
    }
};

class TactileOptionWheelGuard final : public QObject {
public:
    explicit TactileOptionWheelGuard(QScrollArea *scroll):QObject(scroll),m_scroll(scroll) {}
protected:
    bool eventFilter(QObject *target,QEvent *event) override {
        if(event->type()==QEvent::Wheel) {
            // Route option wheels to the page explicitly. Popup wheels are
            // consumed locally so they cannot edit or scroll the option list.
            auto *control=qobject_cast<QWidget *>(target);
            auto *wheel=static_cast<QWheelEvent *>(event);event->accept();
            if(control&&control->window()==m_scroll->window()) {
                QWheelEvent pageWheel(m_scroll->viewport()->mapFromGlobal(wheel->globalPosition()),wheel->globalPosition(),
                    wheel->pixelDelta(),wheel->angleDelta(),wheel->buttons(),wheel->modifiers(),wheel->phase(),wheel->inverted());
                QApplication::sendEvent(m_scroll->viewport(),&pageWheel);
            }
            return true;
        }
        return QObject::eventFilter(target,event);
    }
private:
    QScrollArea *m_scroll;
};

inline void guardTactileSettingsWheel(QWidget *scope, QScrollArea *scroll)
{
    auto *guard = new TactileOptionWheelGuard(scroll);
    for (auto *combo : scope->findChildren<QComboBox *>()) {
        combo->installEventFilter(guard);
        if (auto *edit = combo->lineEdit()) edit->installEventFilter(guard);
        combo->view()->installEventFilter(guard);
        combo->view()->viewport()->installEventFilter(guard);
    }
    for (auto *spin : scope->findChildren<QAbstractSpinBox *>()) {
        spin->installEventFilter(guard);
        for (auto *edit : spin->findChildren<QLineEdit *>()) edit->installEventFilter(guard);
    }
    for (auto *slider : scope->findChildren<QSlider *>()) slider->installEventFilter(guard);
}

class TactileSettingsCombo : public QComboBox {
public:
    using QComboBox::QComboBox;
protected:
    void paintEvent(QPaintEvent *event) override {
        QComboBox::paintEvent(event);
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(palette().color(isEnabled()?QPalette::Active:QPalette::Disabled,QPalette::Text),1));
        const QPointF center(width()-14,height()/2.0);
        QPainterPath chevron;chevron.moveTo(center+QPointF(-3,-1.5));chevron.lineTo(center+QPointF(0,1.5));chevron.lineTo(center+QPointF(3,-1.5));painter.drawPath(chevron);
    }
};

template<class Spin> class TactileSettingsSpin final : public Spin {
public:
    using Spin::Spin;
protected:
    void paintEvent(QPaintEvent *event) override {
        Spin::paintEvent(event);
        QStyleOptionSpinBox option;this->initStyleOption(&option);
        QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
        const auto arrow=[&](QStyle::SubControl button,bool up,bool canStep) {
            const auto area=this->style()->subControlRect(QStyle::CC_SpinBox,&option,button,this);
            if(area.isEmpty())return;
            painter.setPen(QPen(this->palette().color(this->isEnabled()&&canStep?QPalette::Active:QPalette::Disabled,QPalette::Text),1));
            const QPointF center=QRectF(area).center();const qreal direction=up?-1:1;
            QPainterPath path;path.moveTo(center+QPointF(-3,-1.5*direction));path.lineTo(center+QPointF(0,1.5*direction));path.lineTo(center+QPointF(3,-1.5*direction));painter.drawPath(path);
        };
        arrow(QStyle::SC_SpinBoxUp,true,option.stepEnabled.testFlag(QAbstractSpinBox::StepUpEnabled));
        arrow(QStyle::SC_SpinBoxDown,false,option.stepEnabled.testFlag(QAbstractSpinBox::StepDownEnabled));
    }
};

inline QDoubleSpinBox *tactileGainControl(const char *name, double maximum, double step)
{
    auto *spin = new TactileSettingsSpin<QDoubleSpinBox>;
    spin->setObjectName(name);
    spin->setRange(tactileGlyphs::MinimumGain, maximum);
    spin->setDecimals(1);
    spin->setSingleStep(step);
    spin->setValue(1);
    return spin;
}

inline void translateTactileGains(QDoubleSpinBox *display, QDoubleSpinBox *thickness, QDoubleSpinBox *resultant)
{
    const auto unit = QCoreApplication::translate("TactileVisualizationWidget", "x");
    tactileSettingCaption(display, QCoreApplication::translate("TactileVisualizationWidget", "Display gain"), unit);
    tactileSettingCaption(thickness, QCoreApplication::translate("TactileVisualizationWidget", "Arrow thickness gain"), unit);
    tactileSettingCaption(resultant, QCoreApplication::translate("TactileVisualizationWidget", "Resultant arrow size gain"), unit);
}

inline void sizeTactileSettingsCombo(QComboBox *combo, int minimumWidth = 96, bool fitText = true)
{
    int width = minimumWidth;
    if (fitText) {
        for (int i = 0; i < combo->count(); ++i)
            width = qMax(width, combo->fontMetrics().horizontalAdvance(combo->itemText(i)) + 48);
    }
    combo->setProperty("tactileCompactControl", true);
    combo->setFixedSize(width, 30);
}

inline void sizeTactileSettingsSpins(QWidget *scope)
{
    for (auto *spin : scope->findChildren<QAbstractSpinBox *>()) {
        spin->setProperty("tactileCompactControl", true);
        spin->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
        spin->setFixedSize(96, 30);
    }
}

class TactileForceScale final : public QWidget {
public:
    explicit TactileForceScale(QWidget *parent = nullptr) : QWidget(parent) { setFixedHeight(32); }
    void setCaption(const QString &caption) { m_caption = caption; update(); }
    void setPressureScale(double maximum, const QGradientStops &stops) {
        if (m_maximum == maximum && m_lowPressureStops == stops) return;
        m_maximum = maximum;
        m_lowPressureStops = stops;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        const QRectF bar(8, 2, width() - 16, 8);
        const QRectF labels(8, 12, width() - 16, 18);
        QLinearGradient gradient(bar.topLeft(), bar.topRight());
        for (int i = 0; i <= 10; ++i) {
            const double fraction = i / 10.;
            if (!m_lowPressureStops.isEmpty() && fraction <= m_lowPressureStops.back().first) continue;
            gradient.setColorAt(fraction, tactileGlyphs::forceColor(fraction * tactileGlyphs::PressureColorMaximum));
        }
        for (const auto &stop : m_lowPressureStops) gradient.setColorAt(stop.first, stop.second);
        painter.fillRect(bar, gradient);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(labels, Qt::AlignLeft, QStringLiteral("0"));
        painter.drawText(labels, Qt::AlignHCenter, m_caption);
        painter.drawText(labels, Qt::AlignRight, QString::number(m_maximum));
    }

private:
    QString m_caption;
    double m_maximum = tactileGlyphs::PressureColorMaximum;
    QGradientStops m_lowPressureStops;
};

class TactileFoldButton final : public QToolButton {
public:
    TactileFoldButton() {setCheckable(true);setFixedSize(32,32);setCursor(Qt::PointingHandCursor);}
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto group=isEnabled()?QPalette::Active:QPalette::Disabled;
        p.setPen(Qt::NoPen);p.setBrush(palette().color(group,isDown()?QPalette::Mid:underMouse()?QPalette::Midlight:QPalette::AlternateBase));
        p.drawRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5),11,11);
        p.translate(width()/2.0,height()/2.0);
        p.setPen(QPen(palette().color(group,QPalette::Text),1.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        QPainterPath corners;
        if(isChecked()) {
            corners.moveTo(-6,-1);corners.lineTo(-6,-6);corners.lineTo(-1,-6);
            corners.moveTo(1,6);corners.lineTo(6,6);corners.lineTo(6,1);
        } else {
            corners.moveTo(-6,-1);corners.lineTo(-1,-1);corners.lineTo(-1,-6);
            corners.moveTo(1,6);corners.lineTo(1,1);corners.lineTo(6,1);
        }
        p.drawPath(corners);
        if(hasFocus()){p.setBrush(Qt::NoBrush);p.setPen(QPen(palette().color(group,QPalette::Highlight),1,Qt::DotLine));p.drawRoundedRect(QRectF(-13,-13,26,26),9,9);}
    }
};

// Local display-only buttons. Animate the paint, never the layout or selection data.
class TactileChoiceButton final : public QPushButton {
public:
    struct DotIcon {
        QVector<QPointF> centers;
        qreal radius = 2.5;
    };

    explicit TactileChoiceButton(int finger=-1,QWidget *parent=nullptr)
        : TactileChoiceButton(sensorIcon(finger), parent) {}

    explicit TactileChoiceButton(const DotIcon &icon, QWidget *parent=nullptr) : QPushButton(parent), m_icon(icon) {
        setCheckable(true);setCursor(Qt::PointingHandCursor);
        setSizePolicy(m_icon.centers.isEmpty()?QSizePolicy::Expanding:QSizePolicy::Fixed,QSizePolicy::Fixed);
        if (m_icon.centers.isEmpty()) setMinimumSize(60, 32);
        m_animation.setDuration(150);m_animation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_animation,&QVariantAnimation::valueChanged,this,[this](const QVariant &v){m_emphasis=v.toReal();update();});
        connect(this,&QPushButton::toggled,this,[this]{animate();});
    }
    QSize sizeHint() const override
    {
        if (m_icon.centers.isEmpty()) return QSize(fontMetrics().horizontalAdvance(text()) + 30, 34);
        auto bold = font();
        bold.setBold(true);
        const QFontMetrics metrics(bold);
        int captionWidth = 69;
        for (const auto &word : text().split(' '))
            captionWidth = qMax(captionWidth, metrics.horizontalAdvance(word) + 2);
        return QSize(captionWidth + 8, 84 + captionHeight(captionWidth));
    }
    QSize minimumSizeHint() const override { return sizeHint(); }
protected:
    void enterEvent(QEnterEvent *e) override {m_hovered=true;animate();QPushButton::enterEvent(e);}
    void leaveEvent(QEvent *e) override {m_hovered=false;animate();QPushButton::leaveEvent(e);}
    void hideEvent(QHideEvent *e) override {m_animation.stop();m_hovered=false;m_emphasis=isChecked()?1:0;QPushButton::hideEvent(e);}
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto group=isEnabled()?QPalette::Active:QPalette::Disabled;
        const auto base=palette().color(group,QPalette::Base),accent=palette().color(group,QPalette::Highlight);
        auto blend=[](QColor a,QColor b,qreal t){return QColor::fromRgbF(a.redF()*(1-t)+b.redF()*t,a.greenF()*(1-t)+b.greenF()*t,a.blueF()*(1-t)+b.blueF()*t);};
        const QRectF card=QRectF(rect()).adjusted(2,2, -2,-2).translated(0,isDown()?1:0);
        p.setBrush(blend(base,accent,0.06+0.15*m_emphasis));
        p.setPen(QPen(blend(palette().color(group,QPalette::Mid),accent,m_emphasis),isChecked()?1.6:1));
        const bool hasIcon = !m_icon.centers.isEmpty();
        const qreal cornerRadius = hasIcon ? 16 : card.height()/2;
        p.drawRoundedRect(card,cornerRadius,cornerRadius);
        if(hasIcon){
            p.save();p.translate(width()/2.0,48-m_emphasis*2);p.scale(1+m_emphasis*.08,1+m_emphasis*.08);
            p.setPen(Qt::NoPen);p.setBrush(accent);
            for (const auto &center : m_icon.centers)
                p.drawEllipse(center, m_icon.radius, m_icon.radius);
            p.restore();
        }
        auto f=font();f.setBold(isChecked());p.setFont(f);p.setPen(palette().color(group,QPalette::Text));
        const int caption = hasIcon ? captionHeight(width() - 8) : 0;
        p.drawText(hasIcon?QRectF(4,height()-5-caption,width()-8,caption):card,Qt::AlignCenter|Qt::TextWordWrap,text());
        if(hasFocus()){p.setBrush(Qt::NoBrush);p.setPen(QPen(accent,1,Qt::DotLine));p.drawRoundedRect(card.adjusted(3,3,-3,-3),12,12);}
    }
private:
    static DotIcon sensorIcon(int finger)
    {
        DotIcon icon;
        if (finger >= 0) {
            for (const auto &point : tactile::sensorLayout(finger).points)
                icon.centers.append({(point.position.x() - .5) * 65, (point.position.y() - .5) * 65});
        }
        return icon;
    }
    int captionHeight(int width) const
    {
        auto bold = font();
        bold.setBold(true);
        const QFontMetrics metrics(bold);
        return qMax(32, metrics.boundingRect(QRect(0, 0, width, 0), Qt::TextWordWrap, text()).height() + 4);
    }
    void animate(){const qreal target=isChecked()?1:(m_hovered?.55:0);m_animation.stop();if(!isVisible()){m_emphasis=target;update();return;}m_animation.setStartValue(m_emphasis);m_animation.setEndValue(target);m_animation.start();}
    DotIcon m_icon;
    bool m_hovered=false;
    qreal m_emphasis=0;
    QVariantAnimation m_animation;
};

inline void applyTactileSettingsStyle(QWidget *body, const QPalette &appearance)
{
    const bool dark=appearance.color(QPalette::Base).lightness()<128;
    // Re-polishing the owner itself can discard an explicit external palette.
    // Keep this stylesheet inside the scrolling content and preserve the owner.
    const auto settingsStyle=QString::fromLatin1(R"(
        QWidget#tactileDisplayControls, QWidget#tactileSerialControls, QWidget[tactileSettingsPanel="true"] {
            background: %4; border: 1px solid %1; border-radius: 12px;
        }
        QWidget[tactileSettingRow="true"] { border: 0; border-bottom: 1px solid %1; }
        QLabel[tactileUnit="true"] { color: %2; }
        QComboBox[tactileCompactControl="true"], QAbstractSpinBox[tactileCompactControl="true"] {
            background: %4; color: %6; border: 1px solid %1; border-radius: 8px; padding: 3px 8px;
        }
        QComboBox[tactileCompactControl="true"]::drop-down { border: 0; background: transparent; width: 24px; }
        QComboBox[tactileCompactControl="true"]::down-arrow { image: none; width: 0; height: 0; }
        QComboBox[tactileCompactControl="true"] QLineEdit { background: transparent; border: 0; padding: 0; }
        QAbstractSpinBox[tactileCompactControl="true"] { padding-right: 24px; }
        QAbstractSpinBox[tactileCompactControl="true"]::up-button {
            subcontrol-origin: border; subcontrol-position: top right; width: 20px; height: 14px;
            background: transparent; border: 0; border-left: 1px solid %1; border-top-right-radius: 7px;
        }
        QAbstractSpinBox[tactileCompactControl="true"]::down-button {
            subcontrol-origin: border; subcontrol-position: bottom right; width: 20px; height: 14px;
            background: transparent; border: 0; border-left: 1px solid %1; border-bottom-right-radius: 7px;
        }
        QAbstractSpinBox[tactileCompactControl="true"]::up-button:hover,
        QAbstractSpinBox[tactileCompactControl="true"]::down-button:hover { background: %3; }
        QComboBox[tactileCompactControl="true"]:focus, QAbstractSpinBox[tactileCompactControl="true"]:focus {
            border-color: %5;
        }
        QComboBox[tactileCompactControl="true"]:disabled, QAbstractSpinBox[tactileCompactControl="true"]:disabled {
            color: %2; background: %3;
        }
        QPushButton[tactileCompactControl="true"] {
            background: %7; border: 1px solid transparent; border-radius: 8px; padding: 3px 8px;
        }
        QPushButton[tactileCompactControl="true"]:hover { background: %8; }
        QPushButton[tactileCompactControl="true"]:pressed { background: %9; }
        QPushButton[tactileCompactControl="true"]:checked { border-color: %5; }
        QPushButton[tactileCompactControl="true"]:focus { border-color: %5; }
        QPushButton[tactileCompactControl="true"]:disabled { color: %2; }
    )").arg(dark?"#454950":"#e7e7e7",dark?"#999da5":"#858585",dark?"#30343b":"#f5f5f5",
        appearance.color(QPalette::Base).name(),appearance.color(QPalette::Highlight).name(),appearance.color(QPalette::Text).name(),
        UiStyle::actionButtonColor(appearance,UiStyle::ButtonState::Normal).name(),
        UiStyle::actionButtonColor(appearance,UiStyle::ButtonState::Hovered).name(),
        UiStyle::actionButtonColor(appearance,UiStyle::ButtonState::Pressed).name());
    // Dock transitions may report an unchanged palette. Avoid a full widget
    // re-polish in that path, which can stall frame delivery and focus handling.
    const bool restyle=body->styleSheet()!=settingsStyle;
    if(!restyle&&body->palette()==appearance)return;
    if(restyle)body->setStyleSheet(settingsStyle);
    body->setPalette(appearance);
    // Styled descendants do not inherit subsequent palette changes by default.
    for(auto *control:body->findChildren<QWidget *>())control->setPalette(appearance);
}
