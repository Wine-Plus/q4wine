#include <QCryptographicHash>

#include "backend/downloader.h"
#include "testutil.h"

using namespace testutil;

class TestDownloader : public QObject {
  Q_OBJECT
  Sandbox sandbox;

  static QString md5(const QByteArray &d) {
    return QString::fromLatin1(QCryptographicHash::hash(d, QCryptographicHash::Md5).toHex());
  }

 private slots:
  void fetchesAndVerifiesFileUrl() {
    const QByteArray payload(300000, 'p');
    const QString src = sandbox.path("src/payload.bin");
    QVERIFY(writeFile(src, payload));

    q4w::Downloader dl(sandbox.path("cache-a"));
    q4w::DownloadRequest req;
    req.url = QUrl::fromLocalFile(src);
    req.md5 = md5(payload);
    QString error;
    const QString got = dl.fetch(req, {}, &error);
    QVERIFY2(!got.isEmpty(), qPrintable(error));
    QCOMPARE(readFile(got), payload);

    // Second fetch reuses the cache even if the source disappears.
    QFile::remove(src);
    QString again = dl.fetch(req, {}, &error);
    QCOMPARE(again, got);
  }

  void rejectsChecksumMismatchAndLeavesNoFile() {
    const QString src = sandbox.path("src/other.bin");
    QVERIFY(writeFile(src, "hello"));
    q4w::Downloader dl(sandbox.path("cache-b"));
    q4w::DownloadRequest req;
    req.url = QUrl::fromLocalFile(src);
    req.md5 = md5("not hello");
    QString error;
    QVERIFY(dl.fetch(req, {}, &error).isEmpty());
    QVERIFY(error.contains("MD5 mismatch"));
    QDirIterator it(sandbox.path("cache-b"), QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(!it.hasNext());
  }

  void sha256IsChecked() {
    const QString src = sandbox.path("src/s.bin");
    QVERIFY(writeFile(src, "abc"));
    q4w::Downloader dl(sandbox.path("cache-c"));
    q4w::DownloadRequest req;
    req.url = QUrl::fromLocalFile(src);
    req.sha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    QString error;
    QVERIFY2(!dl.fetch(req, {}, &error).isEmpty(), qPrintable(error));
    req.sha256[0] = '0';
    QVERIFY(QFile::remove(dl.fetch(q4w::DownloadRequest{req.url, {}, {}, {}, -1})));  // plain fetch works
    QVERIFY(dl.fetch(req, {}, &error).isEmpty());
  }

  void missingSourceFails() {
    q4w::Downloader dl(sandbox.path("cache-d"));
    q4w::DownloadRequest req;
    req.url = QUrl::fromLocalFile(sandbox.path("nope.bin"));
    QString error;
    QVERIFY(dl.fetch(req, {}, &error).isEmpty());
    QVERIFY(!error.isEmpty());
  }

  void rejectsUnsafeNames() {
    q4w::Downloader dl(sandbox.path("cache-e"));
    q4w::DownloadRequest req;
    req.url = QUrl("file:///etc/hostname");
    req.fileName = "../evil";
    QString error;
    QVERIFY(dl.fetch(req, {}, &error).isEmpty());
    QVERIFY(error.contains("Invalid"));
  }
};

QTEST_GUILESS_MAIN(TestDownloader)
#include "test_downloader.moc"
