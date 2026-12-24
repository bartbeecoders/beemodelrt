import QtQuick
import qs.Commons
import qs.Ui

// A button on the bar. BeeModel stays a window of its own: this goes to it, or starts it.
BarWidget {
  id: root
  moduleName: "bart.beemodel"
  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  function open() {
    Util.execArgv([decodeURIComponent(Qt.resolvedUrl("open.sh").toString().replace(/^file:\/\//, ""))])
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    text: "\u{F01A7}"
    tooltipText: "BeeModel"
    onPressed: function(mouseButton) { if (mouseButton === Qt.LeftButton) root.open() }
  }
}
