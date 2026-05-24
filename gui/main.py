"""Entry point for the Magi System PyQt5 GUI.

Run with::

    python -m gui.main           # from repo root
"""

from __future__ import annotations

import sys
from pathlib import Path

from PyQt5.QtWidgets import QApplication, QMessageBox

from .backend.simulator import default_binary_path
from .widgets.main_window import MainWindow


_STYLESHEET = """
QMainWindow { background: #f4f6fb; }
QMenuBar { background: #1f3a5c; color: #f0f4ff; }
QMenuBar::item:selected { background: #335c8a; }
QMenu { background: #f0f4ff; color: #1f3a5c; }
QMenu::item:selected { background: #cdd9ee; }
QDockWidget::title { background: #dbe4f1; padding: 4px; color: #1f3a5c; }
QToolBar { background: #e6ecf6; spacing: 4px; padding: 4px; border: 0; }
QToolBar QToolButton { color: #1f3a5c; padding: 4px 8px; }
QToolBar QToolButton:checked {
    background: #cdd9ee; border: 1px solid #1f3a5c; border-radius: 4px;
}
QStatusBar { background: #1f3a5c; color: #f0f4ff; }
QGroupBox {
    border: 1px solid #c2cde0; border-radius: 6px; margin-top: 12px;
    background: #fbfcff;
}
QGroupBox::title {
    subcontrol-origin: margin; left: 8px; padding: 0 4px;
    color: #1f3a5c; font-weight: 600;
}
QPushButton {
    background: #335c8a; color: white; border: 0; padding: 5px 12px;
    border-radius: 4px;
}
QPushButton:hover { background: #406fa6; }
QPushButton:pressed { background: #234266; }
QLineEdit, QSpinBox, QComboBox {
    border: 1px solid #b6c3d8; border-radius: 3px; padding: 3px; background: white;
}
"""


def main() -> int:
    app = QApplication(sys.argv)
    app.setApplicationName("Magi System")
    app.setStyleSheet(_STYLESHEET)

    binary = default_binary_path()
    if not Path(binary).exists():
        QMessageBox.critical(
            None, "Simulator binary missing",
            f"Could not find the simulator binary at:\n  {binary}\n\n"
            "Build it first with 'make' in the project root, then re-launch the GUI.")
        return 1

    window = MainWindow()
    window.show()
    return app.exec_()


if __name__ == "__main__":
    sys.exit(main())
