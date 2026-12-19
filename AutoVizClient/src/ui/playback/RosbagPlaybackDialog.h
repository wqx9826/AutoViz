#pragma once
#include <QDialog>
#include "core/playback/ExperimentCatalog.h"
#include "core/playback/RosbagPlaybackTypes.h"

class QComboBox;
class QAction;
class QToolButton;
class QLabel;
class QLineEdit;
class QMainWindow;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSlider;
class QTreeWidget;
class QTreeWidgetItem;

namespace autoviz::playback { class LocalRosbagPlaybackSource; class CatalogScanner; }

namespace autoviz::ui::playback {
class RosbagPlaybackDialog final : public QDialog {
    Q_OBJECT
public:
    explicit RosbagPlaybackDialog(autoviz::playback::LocalRosbagPlaybackSource* source,
                                  QMainWindow* parent);
    ~RosbagPlaybackDialog() override;
    void leavePlayback();
    QWidget* stagePanel() const { return m_panel; }
signals:
    void stagePanelChanged();
    void playbackLoading();
    void playbackStarting();
protected:
    void showEvent(QShowEvent* event) override;
private:
    using Bag = autoviz::playback::Experiment;
    void setupUi(QMainWindow* window);
    void refresh();
    void applySnapshot(const QJsonArray& rows);
    void filter();
    void preview();
    void chooseBag();
    void exportCsv();
    bool validPath(const Bag& bag);
    void resizeStages();
    void highlightStage();
    void open(const Bag& bag, qint64 stamp);
    void playAt(qint64 stamp);
    void updateInfo(const autoviz::playback::RosbagInfo& info);
    void updateState(autoviz::playback::PlaybackState state, const QString& text);
    void updatePosition(qint64 relative, qint64 duration);
    const Bag* selected() const;
    autoviz::playback::LocalRosbagPlaybackSource* m_source;
    autoviz::playback::ExperimentCatalog m_catalog;
    Bag m_pending, m_active;
    qint64 m_target = 0;
    QString m_root;
    autoviz::playback::CatalogScanner* m_scan = nullptr;
    QLineEdit* m_search;
    QLabel* m_path;
    QLabel* m_emptyList;
    QAction *m_merge, *m_export;
    QComboBox *m_date, *m_type;
    QLabel *m_summary, *m_status, *m_time, *m_counts, *m_refreshStatus, *m_bagPath;
    QTreeWidget *m_list, *m_stages, *m_nav;
    QWidget *m_panel, *m_transport, *m_detailsPane;
    QToolButton* m_toggle;
    QPushButton* m_stageTitle;
    QLabel* m_taskTime;
    QPlainTextEdit* m_details;
    QProgressBar* m_progress;
    QPushButton *m_playSelected, *m_pause, *m_stop, *m_start, *m_cancel, *m_csv;
    QSlider* m_position;
    bool m_dragging = false;
    bool m_auto = false;
    qint64 m_currentStamp = -1;
    QTreeWidgetItem* m_marked = nullptr;
};
}
