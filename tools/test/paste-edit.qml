import QtQuick
import QtQuick.Window
Window { width: 300; height: 200; visible: true; title: "edit"
  TextEdit { anchors.fill: parent; focus: true; textFormat: TextEdit.PlainText; onTextChanged: console.log("QT TEXT <" + text + ">") } }
