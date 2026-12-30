#include "ocr_worker.h"

#include <QDir>
#include <QTemporaryFile>
#include <string>
#include <exception>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>

using namespace winrt;
using namespace Windows::Graphics::Imaging;
using namespace Windows::Media::Ocr;
using namespace Windows::Storage;
using namespace Windows::Storage::Streams;

struct OcrWorker::Impl {
    bool apartmentInitialized = false;
    OcrEngine engine{nullptr};
    QString languageTag = QStringLiteral("en-US");
};

OcrWorker::OcrWorker(QObject *parent) : QObject(parent), impl_(std::make_unique<Impl>()) {}

OcrWorker::~OcrWorker() {
    if (impl_ && impl_->apartmentInitialized) {
        impl_->engine = nullptr;
        winrt::uninit_apartment();
        impl_->apartmentInitialized = false;
    }
}

void OcrWorker::setLanguage(const QString &languageTag) {
    if (impl_->languageTag == languageTag) return;
    impl_->languageTag = languageTag;
    impl_->engine = nullptr;
}

void OcrWorker::recognize(const QImage &image) {
    if (image.isNull()) {
        emit failed(QStringLiteral("截图为空，无法进行 OCR。"));
        return;
    }
    try {
        if (!impl_->apartmentInitialized) {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            impl_->apartmentInitialized = true;
        }
        if (!impl_->engine) {
            if (impl_->languageTag != QStringLiteral("auto")) {
                const Windows::Globalization::Language selected(
                    winrt::hstring(impl_->languageTag.toStdWString()));
                if (!OcrEngine::IsLanguageSupported(selected)) {
                    emit failed(QStringLiteral("当前 Windows 未安装所选 OCR 语言包：") + impl_->languageTag);
                    return;
                }
                impl_->engine = OcrEngine::TryCreateFromLanguage(selected);
            } else {
                impl_->engine = OcrEngine::TryCreateFromUserProfileLanguages();
            }
            if (!impl_->engine) {
                emit failed(QStringLiteral("Windows OCR 引擎不可用。请在 Windows 语言设置中安装对应的 OCR 语言包，或选择自动/系统语言。"));
                return;
            }
        }

        QTemporaryFile tempFile;
        if (!tempFile.open()) {
            emit failed(QStringLiteral("无法创建 OCR 临时图像文件。"));
            return;
        }
        const QString imagePath = tempFile.fileName();
        tempFile.close();
        QImage ocrImage = image;
        if (ocrImage.width() < 1200)
            ocrImage = ocrImage.scaled(ocrImage.size() * 2, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (!ocrImage.save(imagePath, "PNG")) {
            emit failed(QStringLiteral("无法保存 OCR 截图。"));
            return;
        }

        const StorageFile file = StorageFile::GetFileFromPathAsync(winrt::hstring(imagePath.toStdWString())).get();
        const IRandomAccessStream stream = file.OpenAsync(FileAccessMode::Read).get();
        const BitmapDecoder decoder = BitmapDecoder::CreateAsync(stream).get();
        const SoftwareBitmap bitmap = decoder.GetSoftwareBitmapAsync().get();
        const OcrResult result = impl_->engine.RecognizeAsync(bitmap).get();
        const std::wstring recognizedText = result.Text().c_str();
        const QString text = QString::fromStdWString(recognizedText).simplified();
        emit recognized(text);
    } catch (const winrt::hresult_error &error) {
        emit failed(QStringLiteral("Windows OCR 错误：") + QString::fromStdWString(error.message().c_str()));
    } catch (const std::exception &error) {
        emit failed(QStringLiteral("OCR 错误：") + QString::fromLocal8Bit(error.what()));
    } catch (...) {
        emit failed(QStringLiteral("OCR 遇到未知错误。"));
    }
}
