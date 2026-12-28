#include "TactileGloveWidget.h"
#include "TactileGloveCanvas.h"
#include "shared/TactileGlyphs.h"
#include <QAbstractButton>
#include <QComboBox>
#include <QPainter>
#include <QLayout>
#include <algorithm>

using namespace tactileGlove;

namespace {
constexpr int Pad = 12, Header = 34, Row = 19, Labels = 17, HandLabel = 20;
constexpr int Start[] = {0, 2, 5, 8, 11, FingerRegions, RegionsPerHand};

class RegionButton final : public QAbstractButton {
public:
    explicit RegionButton(QWidget *parent, bool isPeak = false) : QAbstractButton(parent), peak(isPeak)
    {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setAttribute(Qt::WA_Hover);
    }

    int array = -1, point = -1;
    bool selected = false, fault = false, warning = false;
    QColor color;
    const bool peak;

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool hot = isEnabled() && (underMouse() || hasFocus());
        const QRectF bounds = QRectF(rect()).adjusted(1.5, 3.5, -1.5, -3.5);
        painter.setPen(hot || selected ? QPen(QColor("#f3f9ff"), 1.5) : QPen(Qt::NoPen));
        if (peak) {
            painter.setBrush(!isEnabled() ? QColor("#24313e") : hot ? QColor("#185d76") : QColor("#163f52"));
            painter.drawRoundedRect(bounds, 6, 6);
            painter.setPen(isEnabled() ? QColor("#a7f3fc") : QColor("#9aaaba"));
            painter.drawText(rect(), Qt::AlignCenter, fontMetrics().elidedText(text(), Qt::ElideLeft, width() - 12));
            return;
        }
        painter.setBrush(isEnabled() ? color : fault ? QColor("#63462b") : QColor("#303c49"));
        painter.drawRoundedRect(bounds, 3, 3);
        if (warning) {
            painter.setPen(QPen(QColor("#342614"), 1));
            painter.setBrush(QColor("#ffcb69"));
            painter.drawEllipse(bounds.center(), 4, 4);
        }
        if (!isEnabled()) {
            painter.setPen(QPen(fault ? QColor("#ffbe7a") : QColor("#8395a9"), 1.5));
            const auto c = bounds.center();
            painter.drawLine(c + QPointF(-2, fault ? 3 : 0), c + QPointF(2, fault ? -3 : 0));
        }
    }
};
} // namespace

class GloveOverview final : public QWidget {
public:
    GloveOverview()
    {
        setObjectName("gloveOverview");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        peak = new RegionButton(this, true);
        peak->setObjectName("glovePeak");
        for (int i = 0; i < ArrayCount; ++i) {
            auto *bar = new RegionButton(this);
            bar->setObjectName(QStringLiteral("gloveRegion%1").arg(i));
            bar->array = i;
            bars[i] = bar;
        }
    }

    std::array<RegionButton *, ArrayCount> bars;
    RegionButton *peak;
    QString status;
    QColor stateColor;
    QStringList fingers, hands;
    int firstHand = -1, rows = 0;

    void setRows(int first, int count)
    {
        if (firstHand == first && rows == count) return;
        firstHand = first;
        rows = count;
        setFixedHeight(Header + Labels + Row * rows + 5);
        // A hand switch immediately refits the camera against the new viewport.
        if (parentWidget() && parentWidget()->layout()) parentWidget()->layout()->activate();
        layoutControls();
    }

    void resizeEvent(QResizeEvent *) override { layoutControls(); }

    QRect column(int finger) const
    {
        const int w = std::max(1, width() - 2 * Pad - HandLabel);
        const int left = w * finger / FocusAreasPerHand;
        return {Pad + HandLabel + left, Header, std::max(1, w * (finger + 1) / FocusAreasPerHand - left), Labels};
    }

    void layoutControls()
    {
        const int peakWidth = std::min(width() / 2, fontMetrics().horizontalAdvance(QStringLiteral("Peak Fz    65535   ›")) + 30);
        peak->setGeometry(width() - Pad - peakWidth, 2, peakWidth, Header);
        for (auto *bar : bars) {
            const int row = bar->array / RegionsPerHand - firstHand;
            bar->setVisible(row >= 0 && row < rows);
            if (row < 0 || row >= rows) continue;
            const int region = bar->array % RegionsPerHand;
            const int finger = int(model(Hand(bar->array / RegionsPerHand)).regions[region].finger);
            const int cell = region - Start[finger], n = Start[finger + 1] - Start[finger];
            const auto group = column(finger).adjusted(3, 0, -3, 0);
            const int left = group.width() * cell / n;
            bar->setGeometry(group.left() + left, Header + Labels + Row * row,
                             std::max(1, group.width() * (cell + 1) / n - left), Row);
        }
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor("#19212b"));
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(stateColor);
        painter.drawEllipse(QPointF(Pad + 4, Header / 2 + 2), 4, 4);
        painter.setPen(QColor("#e1eaf2"));
        const QRect state(Pad + 16, 2, std::max(0, peak->x() - 2 * Pad - 16), Header);
        painter.drawText(state, Qt::AlignVCenter, fontMetrics().elidedText(status, Qt::ElideRight, state.width()));
        auto small = font();
        small.setPixelSize(12);
        painter.setFont(small);
        painter.setPen(QColor("#b6c7da"));
        for (int f = 0; f < FocusAreasPerHand; ++f) {
            const QRect box = column(f);
            if (f == int(Finger::Palm)) {
                const auto pads = box.adjusted(3, 0, -3, 0);
                const int half = pads.width() / 2;
                painter.drawText(pads.adjusted(0, 0, -half, 0), Qt::AlignCenter, QStringLiteral("A3"));
                painter.drawText(pads.adjusted(half, 0, 0, 0), Qt::AlignCenter, QStringLiteral("E3"));
            } else {
                const auto &label = fingers.value(f);
                painter.drawText(box, Qt::AlignCenter, box.width() > painter.fontMetrics().horizontalAdvance(label) ? label : label.left(1));
            }
        }
        for (int i = 0; i < rows; ++i)
            painter.drawText(QRect(Pad, Header + Labels + Row * i, HandLabel, Row), Qt::AlignVCenter, hands.value(firstHand + i));
    }
};

QWidget *TactileGloveWidget::createOverview()
{
    m_overview = new GloveOverview;
    const auto connectPoint = [this](RegionButton *button) {
        connect(button, &QAbstractButton::clicked, this, [this, button] {
            const int array = button->array, point = button->point;
            if (point < 0 || !m_canvas->visibleValues(array)) return;
            if (source() != Source::Simulation && !m_stream.fresh(array % RegionsPerHand, streamNow())) return;
            inspectPoint(array, point);
            m_canvas->focusSelection();
        });
    };
    connectPoint(m_overview->peak);
    for (auto *bar : m_overview->bars) connectPoint(bar);
    return m_overview;
}

void TactileGloveWidget::updateOverview()
{
    const bool simulation = source() == Source::Simulation;
    const int binding = m_binding->currentIndex() - 1;
    const int first = m_hands != DisplayHands::Both ? int(m_hands) : simulation ? 0 : std::max(0, binding);
    const int rows = m_hands == DisplayHands::Both && simulation ? 2 : 1;
    auto &view = *m_overview;
    view.setRows(first, rows);
    view.fingers = {tr("Thumb"), tr("Index"), tr("Middle finger"), tr("Ring"), tr("Little")};
    view.hands = {tr("L"), tr("R")};
    const double gain = tactileGlyphs::PressureColorMaximum / m_canvas->pressureScaleMaximum();
    const bool receiving = !simulation && m_stream.available(streamNow());
    int available = 0, winner = -1, alerts = 0, total = rows * FingerRegions;
    double maximum = 0;
    // Evaluate only the real sites of the mapped, filtered display. Interpolation and
    // coverage points must never win a peak or turn a missing region into a valid one.
    for (int i = first * RegionsPerHand; i < (first + rows) * RegionsPerHand; ++i) {
        auto *bar = view.bars[i];
        const int region = i % RegionsPerHand;
        const auto *values = m_canvas->visibleValues(i);
        const auto &layout = patchLayout(region);
        bar->selected = i == m_selectedArray;
        // Absent palm stations are optional, including on legacy recordings.
        if (region >= FingerRegions && (values || m_stream.regions[region].observations)) ++total;
        bar->fault = receiving && i / RegionsPerHand == binding && !values &&
                     (region < FingerRegions || m_stream.regions[region].observations);
        bar->warning = !simulation && values && region < FingerRegions && m_stream.health.regions[region].warnings();
        if (bar->warning) ++alerts;
        bar->setEnabled(values != nullptr);
        bar->point = layout.referencePoint;
        double pressure = 0;
        if (values) {
            ++available;
            for (int p = 0; p < layout.nativeCount; ++p) {
                if ((*values)[p].z > pressure) {
                    pressure = (*values)[p].z;
                    bar->point = p;
                }
            }
            if (pressure > maximum) {
                maximum = pressure;
                winner = i;
            }
            bar->color = tactileGlyphs::forceColor(pressure * gain);
        }
        const int index = m_arrayChoice->findData(i);
        if (index >= 0) bar->setAccessibleName(m_arrayChoice->itemText(index));
    }
    auto *peak = view.peak;
    peak->array = winner;
    peak->point = winner < 0 ? -1 : view.bars[winner]->point;
    peak->setEnabled(winner >= 0);
    peak->setText(tr("Peak Fz  %1").arg(winner < 0 ? QStringLiteral("—") : QString::number(qRound(maximum)) + QStringLiteral("  ›")));
    peak->setAccessibleName(winner < 0 ? peak->text() :
        tr("Locate peak · %1 · P%2").arg(m_arrayChoice->itemText(m_arrayChoice->findData(winner))).arg(peak->point + 1));
    const QString sourceName = simulation ? tr("Simulation") : m_replay.isOpen() ? tr("Recording")
        : m_transport->currentIndex() == 0 ? QStringLiteral("USB") : QStringLiteral("UDP");
    const bool unbound = !simulation && binding != first;
    view.status = sourceName + QStringLiteral("   ·   ") +
        (unbound ? tr("Unbound hand") : tr("%1/%2 active").arg(available).arg(total));
    if (alerts) view.status += tr(" · %1 with alerts").arg(alerts);
    view.stateColor = simulation ? QColor("#65bafe") : available == total && !alerts ? QColor("#46dba4")
        : receiving && !unbound ? QColor("#ffba69") : QColor("#8594a4");
    view.setAccessibleName(view.status);
    view.update();
}
