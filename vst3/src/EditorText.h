/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "EditorLayout.h"
#include "LyricInsertion.h"
#include <memory>
#include <functional>
#include <string>
namespace voice {
// Platform text entry is separate from the VSTGUI controls. Offsets are UTF-16,
// matching the source ranges used by the pronunciation engine.
class EditorText {
public:
    std::function<PhonemeRowFlags()> phonemeRowFlags;
    virtual ~EditorText() = default;
    virtual bool valid() const = 0;
    // Pass the row index when typing over a whole selected line, otherwise -1.
    virtual void setChangeCallback(std::function<void(int)> callback) = 0;
    // A direct click selects a logical line; editing or moving the caret does not.
    virtual void setLineClickCallback(std::function<void(int)> callback) = 0;
    // Editors with a MIDI-note gutter expose this row conversion button.
    virtual void setConvertCallback(std::function<void(int)> callback) { (void)callback; }
    virtual std::string value() const = 0;
    virtual void setValue(const std::string&) = 0;
    virtual void showConvertedRow(int, const std::string& document) { setValue(document); }
    virtual bool hasFocus() const = 0;
    virtual void setVisible(bool visible) = 0;
    // Called on the UI thread; platform editors may show a subtle line marker.
    virtual void setActiveLine(int line) { (void)line; }
    // An independent highlight must not alter the user's caret or selection.
    virtual bool independentWordHighlight() const { return false; }
    virtual void selectWord(int line, unsigned first, unsigned last) = 0;
    virtual void clearSelection() = 0;
};
std::unique_ptr<EditorText> createEditorText(void* nativeParent, layout::Rect rect);
}
