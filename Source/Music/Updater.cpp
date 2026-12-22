// Canopy Keys - finds, downloads and opens the newest release.
// Copyright (c) 2026 John Carl Tagbor (Tagbor Audio). MIT License.

#include "Updater.h"
#include <juce_cryptography/juce_cryptography.h>

namespace canopy
{
static const char* const kReleases = "https://github.com/jctagbor/canopy-keys/releases/";

juce::String Updater::platformSuffix()
{
   #if JUCE_MAC
    return "-mac.dmg";
   #elif JUCE_WINDOWS
    return "-windows-setup.exe";
   #elif JUCE_ANDROID
    return "-android.apk";
   #else
    return {};
   #endif
}

bool Updater::isNewer (const juce::String& a, const juce::String& b)
{
    const auto x = juce::StringArray::fromTokens (a, ".", {}), y = juce::StringArray::fromTokens (b, ".", {});
    for (int i = 0; i < juce::jmax (x.size(), y.size()); ++i)
        if (x[i].getIntValue() != y[i].getIntValue()) return x[i].getIntValue() > y[i].getIntValue();
    return false;
}

Release Updater::parse (const juce::String& json, const juce::String& suffix)
{
    const auto v = juce::JSON::parse (json);
    Release r;
    r.version = v.getProperty ("tag_name", "").toString().trimCharactersAtStart ("v");
    r.page = v.getProperty ("html_url", "").toString();
    if (! r.version.containsOnly ("0123456789.") || ! r.page.startsWith (kReleases)) return {};
    if (const auto* assets = v.getProperty ("assets", {}).getArray())
        for (const auto& a : *assets)
        {
            const auto url = a.getProperty ("browser_download_url", "").toString();
            if (suffix.isEmpty() || ! url.endsWith (suffix) || ! url.startsWith (kReleases)) continue;
            r.url = url;
            r.bytes = (juce::int64) a.getProperty ("size", 0);
            const auto digest = a.getProperty ("digest", "").toString();
            if (digest.startsWith ("sha256:")) r.sha256 = digest.substring (7).toLowerCase();
        }
    return r;
}

void Updater::check (std::function<void (bool, Release)> done)
{
    if (busy()) return;
    work = [this, done]
    {
        int status = 0;
        auto in = juce::URL ("https://api.github.com/repos/jctagbor/canopy-keys/releases/latest")
                      .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                              .withConnectionTimeoutMs (10000).withStatusCode (&status)
                                              .withExtraHeaders ("User-Agent: CanopyKeys\r\nAccept: application/vnd.github+json"));
        Release r;
        const bool reached = in != nullptr && status == 200;
        if (reached) r = parse (in->readEntireStreamAsString(), platformSuffix());
        if (threadShouldExit()) return;
        if (! isNewer (r.version, JucePlugin_VersionString)) r = {};
        juce::MessageManager::callAsync ([done, reached, r] { done (reached, r); });
    };
    startThread (juce::Thread::Priority::low);
}

void Updater::download (const Release& r, std::function<void (juce::File, juce::String)> done)
{
    if (busy()) return;
    fraction = 0.0f;
    work = [this, r, done]
    {
        juce::String error;
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Canopy Keys update");
        dir.createDirectory();
        const auto dest = dir.getChildFile (juce::File::createLegalFileName (r.url.fromLastOccurrenceOf ("/", false, false)));
        dest.deleteFile();
        int status = 0;
        auto in = juce::URL (r.url).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                           .withConnectionTimeoutMs (15000).withNumRedirectsToFollow (8).withStatusCode (&status));
        if (in == nullptr || status != 200) error = "The update couldn't be downloaded. Check your internet connection and try again.";
        else
        {
            {
                juce::FileOutputStream out (dest);
                juce::HeapBlock<char> buf (1 << 17);
                juce::int64 got = 0;
                bool ok = out.openedOk();
                while (ok && ! threadShouldExit())
                {
                    const int n = in->read (buf.get(), 1 << 17);
                    if (n <= 0) break;
                    ok = out.write (buf.get(), (size_t) n);
                    got += n;
                    fraction = (float) ((double) got / (double) juce::jmax ((juce::int64) 1, r.bytes));
                }
                if (! ok) error = "The update couldn't be saved. Is the disk full?";
            }
            // Never open an installer that isn't byte for byte what was published.
            if (error.isEmpty() && ! threadShouldExit()
                && (dest.getSize() != r.bytes || (r.sha256.isNotEmpty() && juce::SHA256 (dest).toHexString().toLowerCase() != r.sha256)))
                error = "The download didn't arrive complete. Please try again.";
        }
        if (threadShouldExit()) return;
        if (error.isNotEmpty()) dest.deleteFile();
        juce::MessageManager::callAsync ([done, dest, error] { done (error.isEmpty() ? dest : juce::File(), error); });
    };
    startThread (juce::Thread::Priority::low);
}
} // namespace canopy
