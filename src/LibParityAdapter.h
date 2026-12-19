#ifndef LIB_PARITY_ADAPTER_H
#define LIB_PARITY_ADAPTER_H

#include <memory>
#include <mutex>
#include <vector>

#include "GameConstantsAndTypes.h"
#include "NoteAnnotation.h"
#include "TechCounts.h"

class Steps;
class TimingData;

// Tech analysis in the background, with libparity (extern/libparity);
// dance-double charts are analyzed with StepParity instead.
namespace LibParityAdapter {

bool SupportsStepsType(StepsType st);

// libparity's two-letter code of a tech ("XO"), nullptr past the last one;
// `tech` is a bit index of NoteAnnotation::parityTechs.
const char* TechCode(int tech);

// One chart's result, filled in by the background thread: an entry per
// player the chart is split into, otherwise one. With `failed`, the notes
// couldn't be loaded or the engine gave up, and the rest means nothing.
struct TechAnalysis {
  std::mutex mutex;
  bool done = false;
  bool failed = false;
  std::vector<TechCounts> counts;
  std::vector<std::vector<NoteAnnotation>> annotations;
};

// Hands a copy of the chart to the background thread, which loads its notes
// and analyzes them, and returns the analysis it will fill in. The latest
// chart queued goes first; an analysis nobody holds any more by the time its
// turn comes is skipped.
std::shared_ptr<TechAnalysis> QueueAnalysis(
    std::unique_ptr<Steps> chart, const TimingData& timing);

}  // namespace LibParityAdapter

#endif
