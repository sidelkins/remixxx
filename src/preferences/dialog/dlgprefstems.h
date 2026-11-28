// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <memory>

#include "preferences/dialog/dlgpreferencepage.h"
#include "preferences/usersettings.h"

class Library;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

/// Preferences > Stem Separation: generating stems for tracks with a
/// source separation model, and playing them in stem decks.
class DlgPrefStems : public DlgPreferencePage {
    Q_OBJECT
  public:
    DlgPrefStems(QWidget* pParent,
            UserSettingsPointer pConfig,
            std::shared_ptr<Library> pLibrary);

  public slots:
    void slotApply() override;
    void slotUpdate() override;
    void slotResetToDefaults() override;
    void slotShow() override;

  private slots:
    void slotBrowseModelDirectory();
    void slotOpenCacheDirectory();
    void slotClearCache();
    void updateStatus();

  private:
    const UserSettingsPointer m_pConfig;
    const std::shared_ptr<Library> m_pLibrary;

    QCheckBox* m_pPlaybackEnabled;
    QComboBox* m_pPreset;
    QLabel* m_pPresetDescription;
    QSpinBox* m_pThreads;
    QLineEdit* m_pModelDirectory;
    QLabel* m_pModelStatus;
    QLabel* m_pCacheStatus;
};

// [End of AI-generated text.]
