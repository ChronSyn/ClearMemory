// The disclaimer shown by the app at every start and by ClearMemoryCLI (accepted with --agree-disclaimer).
// Keep README.md's "Disclaimer" section in step with this text.
#pragma once

struct DisclaimerPart {
    const wchar_t* heading;
    const wchar_t* text;
};

#define DISCLAIMER_TITLE L"Before you start"

// Shown with the SSD-friendly mode switch (on the "Before you start" page and in Settings).
#define SSD_MODE_LABEL L"SSD-friendly mode"
#define SSD_MODE_HELP  L"Skips Working sets and Modified page list, the steps that lead to pagefile writes. " \
                       L"Only the standby lists are cleared, which writes nothing. Memory in use won't go down; cached memory is freed instead."

static const DisclaimerPart kDisclaimer[] = {
    { L"How clearing uses your drive",
      L"Clearing the modified page list writes data that is waiting in memory to your drive, mostly to the pagefile. "
      L"Clearing working sets moves more data onto that list, so it leads to more writes. "
      L"Clearing the standby list writes nothing, but data it held has to be read from the drive again when it is next needed." },
    { L"SSD wear",
      L"SSDs are rated for a limited amount of data written over their life, shown as TBW (terabytes written). "
      L"A typical 1 TB drive is rated at around 600 TBW, so a clear that writes 15 GB uses about 0.0025% of it. "
      L"Frequent clearing adds up. To keep writes low, turn on SSD-friendly mode (in Settings, or --ssd-friendly in the CLI), "
      L"clear less often, or use the low-memory trigger instead of a timer." },
    { L"Performance",
      L"After a clear, apps and files can load more slowly until Windows rebuilds its cache." },
    { L"No warranty",
      L"Clear Memory is provided \"as is\", without warranty of any kind. It may contain errors and may not meet your requirements. "
      L"You use it at your own risk and are responsible for your system and data, including backups. "
      L"ChronSyn is not liable for any damage, data loss or other loss resulting from its use." },
};

#define DISCLAIMER_ACCEPT L"By choosing I agree, you accept these terms. You'll be asked each time Clear Memory starts."
#define DISCLAIMER_ACCEPTED L"You accepted these terms when Clear Memory started."
