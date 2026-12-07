#include <QApplication>
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QPushButton>
#include <QLabel>
#include <QSlider>
#include <QSerialPort>
#include <QTimer>
#include <QComboBox>
#include <QListWidget>
#include <QDialog>
#include <QFile>

class CncPanel : public QWidget {
    Q_OBJECT
public:
    CncPanel(QWidget *parent = nullptr) : QWidget(parent) {
        setFixedSize(1024, 600);
        setStyleSheet(
            "QWidget { background-color: #181a1f; color: #eceff4; font-family: sans-serif; }"
            "QPushButton { background-color: #2e3440; border: 2px solid #4c566a; border-radius: 8px; font-size: 18px; font-weight: bold; padding: 8px; }"
            "QPushButton:pressed { background-color: #5e81ac; }"
            "QPushButton:checked { background-color: #00897b; border-color: #4db6ac; }"
            "QLabel.dro { background-color: #0f1115; border: 2px solid #3b4252; border-radius: 6px; font-family: monospace; font-size: 28px; font-weight: bold; color: #a3be8c; padding: 6px 12px; }"
        );

        serial = new QSerialPort(this);
        pollTimer = new QTimer(this);
        connect(pollTimer, &QTimer::timeout, this, [this]() {
            if (serial->isOpen()) serial->write("?");
        });
        connect(serial, &QSerialPort::readyRead, this, &CncPanel::onSerialData);

        setupUi();
        connectSerialPort("/dev/ttyS1");
    }

private:
    QSerialPort *serial;
    QTimer *pollTimer;
    QByteArray rxBuf;

    QLabel *lblState, *lblConn;
    QLabel *droX, *droY, *droZ, *droC;
    QComboBox *portBox;
    QPushButton *btnBlue, *btnIR, *btnTestFire;
    QLabel *lblPower;
    QSlider *sliderPower;

    double stepVal = 1.0;
    int feedVal = 3000;
    int laserPower = 10;
    int activeTool = 0;
    bool readingSdList = false;
    QStringList sdFiles;
    QListWidget *sdListWidget = nullptr;

    void setupUi() {
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(10, 10, 10, 10);
        root->setSpacing(10);

        // --- ВЕРХНЯЯ ПАНЕЛЬ СТАТУСА ---
        QHBoxLayout *topBar = new QHBoxLayout();
        lblState = new QLabel("OFFLINE");
        lblState->setStyleSheet("background:#bf616a; color:white; font-size:20px; font-weight:bold; padding:6px 16px; border-radius:6px;");

        portBox = new QComboBox();
        portBox->addItems({"/dev/ttyS1", "/dev/ttyS3", "/dev/ttyS4", "/dev/ttyS5"});
        portBox->setStyleSheet("font-size:16px; padding:6px; background:#2e3440; border:1px solid #4c566a;");
        connect(portBox, &QComboBox::currentTextChanged, this, &CncPanel::connectSerialPort);

        QPushButton *btnHome = new QPushButton("HOME ($H)");
        btnHome->setStyleSheet("background:#3b4252; border-color:#81a1c1; color:#88c0d0;");
        connect(btnHome, &QPushButton::clicked, this, [this]() { sendCmd("$H"); });

        QPushButton *btnUnlock = new QPushButton("UNLOCK ($X)");
        connect(btnUnlock, &QPushButton::clicked, this, [this]() { sendCmd("$X"); });

        QPushButton *btnSd = new QPushButton("SD ФАЙЛЫ");
        btnSd->setStyleSheet("background:#434c5e; border-color:#ebcb8b; color:#ebcb8b;");
        connect(btnSd, &QPushButton::clicked, this, &CncPanel::openSdDialog);

        topBar->addWidget(lblState);
        topBar->addWidget(portBox);
        topBar->addStretch();
        topBar->addWidget(btnHome);
        topBar->addWidget(btnUnlock);
        topBar->addWidget(btnSd);
        root->addLayout(topBar);

        // --- ЦЕНТРАЛЬНАЯ ЗОНА: КООРДИНАТЫ + ПЕРЕЕЗДЫ (JOG) ---
        QHBoxLayout *mid = new QHBoxLayout();
        mid->setSpacing(12);

        // Левая колонка: 4 оси DRO
        QGridLayout *droGrid = new QGridLayout();
        droGrid->setSpacing(8);
        droX = addAxisRow(droGrid, 0, "X (мм)", "G10 L20 P1 X0");
        droY = addAxisRow(droGrid, 1, "Y (мм)", "G10 L20 P1 Y0");
        droZ = addAxisRow(droGrid, 2, "Z (мм)", "G10 L20 P1 Z0");
        droC = addAxisRow(droGrid, 3, "C (град)", "G10 L20 P1 C0");

        QPushButton *btnZeroAll = new QPushButton("ОБНУЛИТЬ ВСЕ ОСИ (ZERO ALL)");
        connect(btnZeroAll, &QPushButton::clicked, this, [this]() { sendCmd("G10 L20 P1 X0 Y0 Z0 C0"); });
        droGrid->addWidget(btnZeroAll, 4, 0, 1, 3);
        mid->addLayout(droGrid, 5);

        // Правая колонка: Кнопки Jog и выбор шага
        QVBoxLayout *jogCol = new QVBoxLayout();
        QGridLayout *jogPad = new QGridLayout();
        jogPad->setSpacing(8);

        jogPad->addWidget(makeJogBtn("Y+", "Y", 1), 0, 1);
        jogPad->addWidget(makeJogBtn("X-", "X", -1), 1, 0);
        jogPad->addWidget(makeJogBtn("X+", "X", 1), 1, 2);
        jogPad->addWidget(makeJogBtn("Y-", "Y", -1), 2, 1);

        jogPad->addWidget(makeJogBtn("Z+ ВВЕРХ", "Z", 1), 0, 3);
        jogPad->addWidget(makeJogBtn("Z- ВНИЗ", "Z", -1), 1, 3);
        jogPad->addWidget(makeJogBtn("C- ВЛЕВО", "C", -1), 2, 0);
        jogPad->addWidget(makeJogBtn("C+ ВПРАВО", "C", 1), 2, 2);
        jogCol->addLayout(jogPad);

        // Выбор шага (0.1 / 1 / 10 / 50)
        QHBoxLayout *stepRow = new QHBoxLayout();
        double steps[4] = {0.1, 1.0, 10.0, 50.0};
        QList<QPushButton*> stepBtns;
        for (double s : steps) {
            QPushButton *b = new QPushButton(QString("Шаг %1").arg(s));
            b->setCheckable(true);
            if (s == 1.0) b->setChecked(true);
            stepBtns.append(b);
            stepRow->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, s, b, stepBtns]() {
                stepVal = s;
                for (auto *other : stepBtns) other->setChecked(other == b);
            });
        }
        jogCol->addLayout(stepRow);
        mid->addLayout(jogCol, 6);
        root->addLayout(mid, 1);

        // --- НИЖНЯЯ ПАНЕЛЬ: ЛАЗЕРЫ И СТАРТ / ПАУЗА / СТОП ---
        QHBoxLayout *bot = new QHBoxLayout();
        bot->setSpacing(10);

        btnBlue = new QPushButton("СИНИЙ 450нм (T0)");
        btnBlue->setCheckable(true);
        btnBlue->setChecked(true);
        btnIR = new QPushButton("ИК 1064нм (T1)");
        btnIR->setCheckable(true);

        connect(btnBlue, &QPushButton::clicked, this, [this]() {
            activeTool = 0; btnBlue->setChecked(true); btnIR->setChecked(false);
            sendCmd("M5"); sendCmd("T0 M6");
        });
        connect(btnIR, &QPushButton::clicked, this, [this]() {
            activeTool = 1; btnIR->setChecked(true); btnBlue->setChecked(false);
            sendCmd("M5"); sendCmd("T1 M6");
        });

        QVBoxLayout *pwrBox = new QVBoxLayout();
        lblPower = new QLabel("Мощность теста: 10%");
        lblPower->setStyleSheet("font-size:16px; font-weight:bold;");
        sliderPower = new QSlider(Qt::Horizontal);
        sliderPower->setRange(1, 100);
        sliderPower->setValue(10);
        sliderPower->setMinimumWidth(180);
        connect(sliderPower, &QSlider::valueChanged, this, [this](int v) {
            laserPower = v;
            lblPower->setText(QString("Мощность теста: %1%").arg(v));
            if (btnTestFire->isChecked()) sendCmd(QString("M3 S%1").arg(v * 10));
        });
        pwrBox->addWidget(lblPower);
        pwrBox->addWidget(sliderPower);

        btnTestFire = new QPushButton("ЛУЧ ТЕСТ");
        btnTestFire->setCheckable(true);
        btnTestFire->setStyleSheet("QPushButton:checked { background:#d08770; color:#181a1f; }");
        connect(btnTestFire, &QPushButton::clicked, this, [this](bool on) {
            if (on) sendCmd(QString("M3 S%1").arg(laserPower * 10));
            else sendCmd("M5");
        });

        QPushButton *btnStart = new QPushButton("СТАРТ");
        btnStart->setStyleSheet("background:#2e7d32; border-color:#66bb6a; min-width:100px;");
        connect(btnStart, &QPushButton::clicked, this, [this]() { if (serial->isOpen()) serial->write("~"); });

        QPushButton *btnPause = new QPushButton("ПАУЗА");
        btnPause->setStyleSheet("background:#ef6c00; border-color:#ffa726; min-width:100px;");
        connect(btnPause, &QPushButton::clicked, this, [this]() { if (serial->isOpen()) serial->write("!"); });

        QPushButton *btnStop = new QPushButton("СТОП");
        btnStop->setStyleSheet("background:#c62828; border-color:#ef5350; min-width:100px;");
        connect(btnStop, &QPushButton::clicked, this, [this]() {
            btnTestFire->setChecked(false);
            if (serial->isOpen()) serial->write("\x18");
        });

        bot->addWidget(btnBlue);
        bot->addWidget(btnIR);
        bot->addLayout(pwrBox);
        bot->addWidget(btnTestFire);
        bot->addStretch();
        bot->addWidget(btnStart);
        bot->addWidget(btnPause);
        bot->addWidget(btnStop);
        root->addLayout(bot);
    }

    QLabel* addAxisRow(QGridLayout *g, int row, const QString &name, const QString &zeroCmd) {
        QLabel *lblName = new QLabel(name);
        lblName->setStyleSheet("font-size:20px; font-weight:bold; color:#88c0d0;");
        QLabel *val = new QLabel("0.000");
        val->setProperty("class", "dro");
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        QPushButton *btnZero = new QPushButton("Zero");
        btnZero->setFixedWidth(80);
        connect(btnZero, &QPushButton::clicked, this, [this, zeroCmd]() { sendCmd(zeroCmd); });
        g->addWidget(lblName, row, 0);
        g->addWidget(val, row, 1);
        g->addWidget(btnZero, row, 2);
        return val;
    }

    QPushButton* makeJogBtn(const QString &title, const QString &axis, int dir) {
        QPushButton *b = new QPushButton(title);
        b->setMinimumHeight(65);
        connect(b, &QPushButton::clicked, this, [this, axis, dir]() {
            sendCmd(QString("$J=G91 %1%2 F%3").arg(axis).arg(stepVal * dir).arg(feedVal));
        });
        return b;
    }

    void connectSerialPort(const QString &portName) {
        if (serial->isOpen()) serial->close();
        serial->setPortName(portName);
serial->setBaudRate(QSerialPort::Baud115200);
if (serial->open(QIODevice::ReadWrite)) {
lblState->setText("CONNECTED");
lblState->setStyleSheet("background:#2e7d32; color:white; font-size:20px; font-weight:bold; padding:6px 16px; border-radius:6px;");
pollTimer->start(250);
} else {
lblState->setText("PORT ERROR");
lblState->setStyleSheet("background:#bf616a; color:white; font-size:20px; font-weight:bold; padding:6px 16px; border-radius:6px;");
}
}
void sendCmd(const QString &cmd) {
if (serial->isOpen()) serial->write((cmd + "\n").toUtf8());
}
void openSdDialog() {
QDialog dlg(this);
dlg.setWindowTitle("Файлы на SD-карте ESP32");
dlg.setFixedSize(600, 420);
QVBoxLayout *l = new QVBoxLayout(&dlg);
sdListWidget = new QListWidget();
sdListWidget->setStyleSheet("font-size:20px; background:#0f1115;");
l->addWidget(sdListWidget);
QHBoxLayout *btns = new QHBoxLayout();
QPushButton *bRun = new QPushButton("ЗАПУСТИТЬ ВЫБРАННЫЙ");
bRun->setStyleSheet("background:#2e7d32;");
QPushButton *bClose = new QPushButton("ЗАКРЫТЬ");
btns->addWidget(bRun);
btns->addWidget(bClose);
l->addLayout(btns);
connect(bRun, &QPushButton::clicked, this, this, &dlg {
if (sdListWidget->currentItem()) {
sendCmd(QString("$SD/Run=%1").arg(sdListWidget->currentItem()->text()));
dlg.accept();
}
});
connect(bClose, &QPushButton::clicked, &dlg, &QDialog::reject);
sdFiles.clear();
readingSdList = true;
sendCmd("$SD/List");
dlg.exec();
readingSdList = false;
sdListWidget = nullptr;
}
private slots:
void onSerialData() {
rxBuf.append(serial->readAll());
while (rxBuf.contains('\n')) {
int idx = rxBuf.indexOf('\n');
QString line = QString::fromUtf8(rxBuf.left(idx)).trimmed();
rxBuf.remove(0, idx + 1);
if (line.startsWith('<') && line.endsWith('>')) {
parseStatus(line);
} else if (readingSdList && line.startsWith("[FILE:")) {
// Формат FluidNC: [FILE:/test.nc|SIZE:1234]
int end = line.indexOf('|');
if (end > 6 && sdListWidget) {
sdListWidget->addItem(line.mid(6, end - 6));
}
}
}
}
void parseStatus(const QString &line) {
QString clean = line.mid(1, line.length() - 2);
QStringList parts = clean.split('|');
if (parts.isEmpty()) return;
lblState->setText(parts[0].toUpper());
for (const QString &p : parts) {
if (p.startsWith("MPos:") || p.startsWith("WPos:")) {
QStringList c = p.mid(5).split(',');
if (c.size() >= 1) droX->setText(c[0]);
if (c.size() >= 2) droY->setText(c[1]);
if (c.size() >= 3) droZ->setText(c[2]);
if (c.size() >= 6) droC->setText(c[5]);
}
}
}
};
int main(int argc, char *argv[]) {
QApplication app(argc, argv);
CncPanel w;
w.showFullScreen();
return app.exec();
}
#include "main.moc"
