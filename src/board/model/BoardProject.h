#pragma once

#include "EclipseExport.h"
#include "board/model/BoardContent.h"

struct BoardFormat {
    enum class Art { KeepSize, ScaleToFit };
    enum class Timing { KeepFrames, KeepDuration };

    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    Art art = Art::KeepSize;
    Timing timing = Timing::KeepDuration;
};

// Where the project was last looked at: saved with the project, never part of undo.
struct BoardView {
    int shot = 0;
    int panel = 0;
    bool fitted = true;
    double zoom = 1.0;
    double rotation = 0.0;
    bool mirror = false;
    QPointF centre = {};
    bool operator==(BoardView const&) const = default;
};

struct ECLIPSE_BOARD_MODEL_API BoardProject {
    enum class SceneGroup { Sequence, Act };

    QString name;
    QString title;
    QString subtitle;
    int width = 1920;
    int height = 1080;
    double fps = 24.0;
    QVector<BoardShot> shots = {};
    QStringList captionFields = Storyboard::defaultCaptionFields();
    BoardSound sound = {};
    QVector<BoardLayer> library = {};
    static constexpr qsizetype maxLibraryItems = 512;
    static constexpr qsizetype maxLibraryName = 128;
    QString episode = {};
    QString copyright = {};
    int startFrame = 0;
    static constexpr int maxStartFrame = 100000000;
    BoardView view = {};
    QString reviewExchangeId = {}; // optional identity of an explicitly prepared review cut

    QString create(QString const& directory, QString* error = nullptr) const;
    bool save(QString const& path, QString* error = nullptr) const;
    static bool open(QString const& path, BoardProject& project, QString* error = nullptr);
    static bool open(QString const& path, BoardProject& project, QString* error, bool* legacy);
    QByteArray toBytes(QString* error = nullptr) const;
    static bool fromBytes(QByteArray const& bytes, BoardProject& project, QString* error = nullptr);
    Storyboard timeline() const;
    QVector<BoardSpan> spans() const;
    QPair<int, int> groupRange(int scene, SceneGroup group) const;
    QString audioPath(QString const& projectFile) const;
    bool reformat(BoardFormat const& format, QString* error = nullptr);
    static bool validFormat(int width, int height, double fps);
    static BoardPanel blankPanel(int frames);
    static bool validName(QString const& name);
};
