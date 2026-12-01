#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// Formula templates for the notepad ("Insert template …", since 0.13.0,
// E14): everyday calculations as a few lines with example numbers and
// English names, which the user then writes over. A fixed list in the
// program: no file, no network. Each one calculates in an empty sheet
// without an error line (TemplateTests keeps the result of each).
namespace NotepadTemplates {

struct Template {
    QString title;    // shown in the list
    QString keywords; // more words the search finds it by (also German)
    QStringList lines;
};

const QList<Template> &all();

} // namespace NotepadTemplates
