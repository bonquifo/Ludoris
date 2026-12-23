#pragma once
// The settings the player states for a run. Ludoris cannot read a game's settings, so anything left as "Not stated"
// stays unknown and is never guessed.
#include "domain/conditions.h"

#include <QDialog>

class QComboBox;
class QLineEdit;
class QSpinBox;

namespace ludoris::desktop {

class ConditionsDialog : public QDialog {
    Q_OBJECT
public:
    explicit ConditionsDialog(const TestConditions& conditions, QWidget* parent = nullptr);

    // The edited settings; what the player entered is marked as entered by hand.
    TestConditions conditions() const;

    void accept() override;

private:
    TestConditions original_;
    QComboBox* resolution_ = nullptr;
    QLineEdit* preset_ = nullptr;
    QSpinBox* scale_ = nullptr;
    QComboBox* upscaler_ = nullptr;
    QComboBox* frameGeneration_ = nullptr;
    QComboBox* rayTracing_ = nullptr;
    QComboBox* cap_ = nullptr;
    QSpinBox* capFps_ = nullptr;
    QComboBox* vsync_ = nullptr;
    QLineEdit* route_ = nullptr;
    QSpinBox* target_ = nullptr;
    QSpinBox* warmup_ = nullptr;
    class QLabel* problem_ = nullptr;
};

}  // namespace ludoris::desktop
