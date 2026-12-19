#include "pch.h"
#include "ShellIcons.h"

#include <ShObjIdl.h>
#include <wincodec.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>

#pragma comment(lib, "windowscodecs.lib")

using namespace winrt;
using namespace Microsoft::UI::Xaml::Media;

namespace Multivy::ShellIcons
{
    namespace
    {
        /// The sizes icon files are drawn at. Asked for another (36 px: 24
        /// at 150 %), the shell scales one of these roughly, and the edges
        /// come out jagged.
        int DrawnSize(int pixels)
        {
            for (int size : { 16, 24, 32, 48, 64, 96, 128, 256 })
                if (size >= pixels) return size;
            return 256;
        }
    }

    namespace
    {
        /// Whether any pixel has some alpha: an old icon without any is
        /// opaque, not invisible.
        bool HasAlpha(HBITMAP bitmap)
        {
            DIBSECTION dib{};
            if (GetObjectW(bitmap, sizeof(dib), &dib) != sizeof(dib) || dib.dsBm.bmBitsPixel != 32 || !dib.dsBm.bmBits)
                return true;
            auto bytes = static_cast<uint8_t const*>(dib.dsBm.bmBits);
            size_t size = static_cast<size_t>(dib.dsBm.bmWidthBytes) * dib.dsBm.bmHeight;
            for (size_t i = 3; i < size; i += 4)
                if (bytes[i]) return true;
            return false;
        }
    }

    ImageSource For(std::wstring const& path, int pixels)
    {
        static std::map<std::pair<std::wstring, int>, ImageSource> kept;
        auto key = std::make_pair(path, pixels);
        if (auto found = kept.find(key); found != kept.end()) return found->second;

        ImageSource result{ nullptr };
        com_ptr<IShellItemImageFactory> factory;
        HBITMAP bitmap = nullptr;
        int drawn = DrawnSize(pixels);
        if (!path.empty() && pixels > 0 &&
            SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(factory.put()))) &&
            SUCCEEDED(factory->GetImage({ drawn, drawn }, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bitmap)))
        {
            // Premultiplied BGRA - what a WriteableBitmap takes - then
            // made smaller smoothly (Fant) from the size it was drawn at to
            // the size it is shown at. Premultiplied first, so the
            // see-through pixels' colours don't bleed into the edges.
            com_ptr<IWICImagingFactory> wic;
            com_ptr<IWICBitmap> source;
            com_ptr<IWICFormatConverter> converter;
            com_ptr<IWICBitmapScaler> scaler;
            UINT width = 0, height = 0;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) &&
                // The shell's colours are straight, not premultiplied: read
                // as premultiplied, the see-through edges shine white on a
                // dark background.
                SUCCEEDED(wic->CreateBitmapFromHBITMAP(bitmap, nullptr, HasAlpha(bitmap) ? WICBitmapUseAlpha : WICBitmapIgnoreAlpha,
                                                       source.put())) &&
                SUCCEEDED(source->GetSize(&width, &height)) && width && height &&
                SUCCEEDED(wic->CreateFormatConverter(converter.put())) &&
                SUCCEEDED(converter->Initialize(source.get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                                nullptr, 0, WICBitmapPaletteTypeCustom)))
            {
                // Its shape kept, its larger side the size asked for.
                UINT longest = std::max(width, height);
                UINT outWidth = std::max(1u, width * pixels / longest);
                UINT outHeight = std::max(1u, height * pixels / longest);
                com_ptr<IWICBitmapSource> shown = converter;
                if ((outWidth != width || outHeight != height) && SUCCEEDED(wic->CreateBitmapScaler(scaler.put())) &&
                    SUCCEEDED(scaler->Initialize(converter.get(), outWidth, outHeight, WICBitmapInterpolationModeFant)))
                    shown = scaler;
                else
                    outWidth = width, outHeight = height;
                Imaging::WriteableBitmap image(static_cast<int>(outWidth), static_cast<int>(outHeight));
                auto buffer = image.PixelBuffer();
                if (SUCCEEDED(shown->CopyPixels(nullptr, outWidth * 4, buffer.Length(), buffer.data())))
                {
                    image.Invalidate();
                    result = image;
                }
            }
            DeleteObject(bitmap);
        }
        kept.emplace(key, result);
        return result;
    }
}
