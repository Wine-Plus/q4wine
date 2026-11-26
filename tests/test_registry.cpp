#include "backend/winetool.h"
#include "testutil.h"

class TestRegistry : public QObject {
  Q_OBJECT

  const QString reg = QStringLiteral(
      "Windows Registry Editor Version 5.00\r\n\r\n"
      "[HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows NT\\CurrentVersion]\r\n"
      "\"ProductName\"=\"Microsoft Windows 10\"\r\n"
      "\"Quoted\"=\"say \\\"hi\\\" C:\\\\dir\"\r\n"
      "\"Unicode\"=\"Grüße\"\r\n"
      "\"CurrentMajorVersionNumber\"=dword:0000000a\r\n"
      "\"Bin\"=hex:01,02,\\\r\n  03\r\n"
      "@=\"default\"\r\n\r\n"
      "[HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows NT\\CurrentVersion\\Sub]\r\n"
      "\"SubOnly\"=\"nope\"\r\n");
  const QString key = QStringLiteral("HKLM\\Software\\Microsoft\\Windows NT\\CurrentVersion");

 private slots:
  void parsesValueTypes() {
    using q4w::WineTool::parseRegValue;
    QCOMPARE(parseRegValue(reg, key, "ProductName"), QString("Microsoft Windows 10"));
    QCOMPARE(parseRegValue(reg, key, "productname"), QString("Microsoft Windows 10"));
    QCOMPARE(parseRegValue(reg, key, "Quoted"), QString("say \"hi\" C:\\dir"));
    QCOMPARE(parseRegValue(reg, key, "Unicode"), QString("Grüße"));
    QCOMPARE(parseRegValue(reg, key, "CurrentMajorVersionNumber"), QString("10"));
    QCOMPARE(parseRegValue(reg, key, "Bin"), QString("hex:01,02,03"));
    QCOMPARE(parseRegValue(reg, key, ""), QString("default"));
  }

  void ignoresSubkeysAndMissing() {
    using q4w::WineTool::parseRegValue;
    QVERIFY(parseRegValue(reg, key, "SubOnly").isEmpty());
    QVERIFY(parseRegValue(reg, key, "Missing").isEmpty());
    QVERIFY(parseRegValue(QString(), key, "ProductName").isEmpty());
  }
};

QTEST_GUILESS_MAIN(TestRegistry)
#include "test_registry.moc"
