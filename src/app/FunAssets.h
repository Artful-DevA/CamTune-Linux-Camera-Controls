// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Params.h"

#include <QDate>
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>

#include <memory>

namespace app::fun {

struct Item {
    QString id;   // stable identifier
    QString name; // shown to the user
};

// Built-in backgrounds, drawn in code and cached as PNG files so they can be
// used like any other background image.
QList<Item> builtinBackgrounds();
QString builtinBackgroundPath(const QString &id); // renders on first use
QImage builtinBackgroundPreview(const QString &id, int width, int height);
// Whether a background path is one of the built-in renders (and which).
QString builtinBackgroundId(const QString &path);

// The user's own files, kept in ~/.local/share/CamTune/<kind>.
enum class Library { Backgrounds, Overlays, Looks };
QString libraryDir(Library kind);
QStringList libraryFiles(Library kind);
// Copies a file into the library (keeping it there even if the original moves).
// Returns the new path, or an empty string with an error message.
QString importToLibrary(Library kind, const QString &sourcePath, QString *error);
bool removeFromLibrary(Library kind, const QString &path);
// Whether a path is inside the library for `kind`.
bool inLibrary(Library kind, const QString &path);

// Display names for the filters.
QString filterName(cam::FunFilter f);

// Seasonal decorations and built-in frame styles, as shown in the UI.
QList<Item> seasonalItems();      // ids as in EffectParams::seasonal
QList<Item> builtinFrames();      // ids as in EffectParams::overlayPath
// The decoration "Automatic" picks for a date ("" in summer).
QString seasonForDate(const QDate &date);

// Name tag, corner badge and greeting text, drawn at their final pixel size.
QImage renderNameTag(const QString &name, const QString &title, int height);
QImage renderBadge(int kind, const QString &text, int height); // kind: 1 clock, 2 live
QImage renderGreeting(const QString &text, int height);

// Converts a QImage to straight ARGB for the renderer, limiting its size.
std::shared_ptr<cam::RgbaImage> toRgba(const QImage &image, int maxDimension);


} // namespace app::fun
