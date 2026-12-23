#include "Editor.h"

#include <QWidget>

Editor::~Editor() = default;

void Editor::attachTo(QWidget *view)
{
    setParent(view);
}

Editor *Editor::fromWidget(QWidget *widget)
{
    return widget ? widget->findChild<Editor *>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}
