#pragma once
#include "core/playback/BagCsvExport.h"
#include "core/playback/ExperimentCatalog.h"
#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QThread;

namespace autoviz::ui::playback {
class CsvExportDialog final : public QDialog {
public:
    CsvExportDialog(const autoviz::playback::Experiment& bag,QWidget* parent);
    ~CsvExportDialog() override;
    void reject() override;
private:
    void start();
    void finish();
    void updateSelection();
    const autoviz::playback::Experiment& m_bag;
    QWidget *m_options, *m_detail;
    QLabel* m_rateLabel;
    QComboBox *m_format, *m_rate;
    QCheckBox* m_coordinates;
    QComboBox* m_range;
    QVector<QCheckBox*> m_checks;
    QLabel* m_status;
    QPushButton *m_save,*m_cancel;
    QThread* m_worker = nullptr;
    autoviz::playback::CsvResult m_result;
};
}
