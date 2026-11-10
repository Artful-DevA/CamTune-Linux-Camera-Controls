// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/Params.h"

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

// Built-in head stickers, drawn in code. The bottom edge of each image is the
// line that sits on the top of the head.
QList<Item> builtinStickers();
QImage builtinSticker(const QString &id);
// EffectParams::sticker value for a built-in sticker.
QString builtinStickerRef(const QString &id);

// Built-in backgrounds, drawn in code and cached as PNG files so they can be
// used like any other background image.
QList<Item> builtinBackgrounds();
QString builtinBackgroundPath(const QString &id); // renders on first use
QImage builtinBackgroundPreview(const QString &id, int width, int height);
// Whether a background path is one of the built-in renders (and which).
QString builtinBackgroundId(const QString &path);

// The user's own files, kept in ~/.local/share/CamTune/<kind>.
enum class Library { Backgrounds, Stickers, Overlays, Looks };
QString libraryDir(Library kind);
QStringList libraryFiles(Library kind);
// Copies a file into the library (keeping it there even if the original moves).
// Returns the new path, or an empty string with an error message.
QString importToLibrary(Library kind, const QString &sourcePath, QString *error);
bool removeFromLibrary(Library kind, const QString &path);
// Whether a path is inside the library for `kind`.
bool inLibrary(Library kind, const QString &path);

// Display names for the fun filters.
QString filterName(cam::FunFilter f);

// Converts a QImage to straight ARGB for the renderer, limiting its size.
std::shared_ptr<cam::RgbaImage> toRgba(const QImage &image, int maxDimension);

// Loads the sticker named by EffectParams::sticker.
QImage loadSticker(const QString &ref);

} // namespace app::fun
