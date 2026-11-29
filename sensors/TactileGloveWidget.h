#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

class TactileGloveWidget final : public QWidget {
    Q_OBJECT
public:
    explicit TactileGloveWidget(QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *) override;

private:
    void retranslate();

    QPushButton *m_connectionButton, *m_displayButton, *m_connect, *m_reset, *m_front;
    QComboBox *m_device, *m_hands, *m_preset;
    QCheckBox *m_arrows;
    QLabel *m_deviceLabel, *m_handsLabel, *m_presetLabel, *m_controlsHint;
    QWidget *m_scale;
};
