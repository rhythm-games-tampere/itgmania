#include "LibParityAdapter.h"

#include <libparity/libparity.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <optional>
#include <string>
#include <thread>

#include "NoteData.h"
#include "NoteDataUtil.h"
#include "RageLog.h"
#include "StepParityDatastructs.h"
#include "StepParityGenerator.h"
#include "Steps.h"
#include "TimingData.h"
#include "global.h"

namespace LibParityAdapter {

namespace {

const char* LayoutName(int numTracks) {
  switch (numTracks) {
    case 4:
      return "dance-single";
    default:
      return nullptr;
  }
}

bool ToNoteType(const TapNote& tn, parity::NoteType& out) {
  switch (tn.type) {
    case TapNoteType_Tap:
      out = parity::NoteType::Tap;
      return true;
    case TapNoteType_HoldHead:
      out = tn.subType == TapNoteSubType_Roll ? parity::NoteType::Roll
                                              : parity::NoteType::Hold;
      return true;
    case TapNoteType_Mine:
      out = parity::NoteType::Mine;
      return true;
    case TapNoteType_Lift:
      out = parity::NoteType::Lift;
      return true;
    case TapNoteType_Fake:
      out = parity::NoteType::Fake;
      return true;
    default:
      return false;
  }
}

// Beats are row / 48 in double precision; seconds come from TimingData, which
// only computes in float. Seconds leave out the global offset and music rate,
// so results don't depend on preferences.
parity::Notedata ToNotedata(const NoteData& in, const TimingData& timing) {
  parity::Notedata notes;
  for (NoteData::all_tracks_const_iterator it =
           in.GetTapNoteRangeAllTracks(0, MAX_NOTE_ROW);
       !it.IsAtEnd(); ++it) {
    parity::NotedataEntry e;
    if (!ToNoteType(*it, e.type)) {
      continue;
    }
    const int row = it.Row();
    e.beat = static_cast<double>(row) / ROWS_PER_BEAT;
    e.col = it.Track();
    e.second = timing.GetElapsedTimeFromBeatNoOffset(NoteRowToBeat(row));
    e.warped = timing.IsWarpAtRow(row);
    e.fake = e.type == parity::NoteType::Fake || timing.IsFakeAtRow(row);
    if (it->type == TapNoteType_HoldHead) {
      e.hold = static_cast<double>(it->iDuration) / ROWS_PER_BEAT;
    }
    notes.push_back(std::move(e));
  }
  std::stable_sort(
      notes.begin(), notes.end(),
      [](const parity::NotedataEntry& a, const parity::NotedataEntry& b) {
        return a.beat < b.beat || (a.beat == b.beat && a.col < b.col);
      });
  return notes;
}

// parity::TechCategory -> TechCountsCategory; Invalid for libparity techs
// ITGmania has no category for (HS, JU, BT, SJ, KS, LX, MD).
TechCountsCategory ToCategory(int tech) {
  switch (tech) {
    case parity::Crossovers:
      return TechCountsCategory_Crossovers;
    case parity::Footswitches:
      return TechCountsCategory_Footswitches;
    case parity::Sideswitches:
      return TechCountsCategory_Sideswitches;
    case parity::Jacks:
      return TechCountsCategory_Jacks;
    case parity::Brackets:
      return TechCountsCategory_Brackets;
    case parity::Doublesteps:
      return TechCountsCategory_Doublesteps;
    default:
      return TechCountsCategory_Invalid;
  }
}

NoteAnnotation MineAnnotation(const parity::AnalysisMineRow& row) {
  NoteAnnotation ann;
  ann.beat = static_cast<float>(row.beat);
  ann.whereTheFeetAre.assign(StepParity::NUM_Foot, StepParity::INVALID_COLUMN);
  ann.parityTechs = static_cast<uint16_t>(row.techs);
  return ann;
}

bool Contains(const std::vector<int>& columns, int col) {
  return std::find(columns.begin(), columns.end(), col) != columns.end();
}

// `out` must be zeroed by the caller. Returns false (and leaves `out` and
// `annotations` untouched) when the chart can't be analyzed.
bool Analyze(
    const char* layoutName, const parity::Notedata& notes, TechCounts& out,
    std::vector<NoteAnnotation>& annotations) {
  const parity::StageLayout* layout = parity::stageLayout(layoutName);
  std::optional<parity::ParityAnalysis> result;
  try {
    result = parity::analyze(layoutName, notes);
  } catch (const std::exception& e) {
    LOG->Warn("libparity failed: %s", e.what());
    return false;
  }
  if (!result || layout == nullptr) {
    return false;
  }

  std::vector<NoteAnnotation> rowAnnotations(result->rows.size());
  std::vector<bool> upNote(result->rows.size()), downNote(result->rows.size());
  for (size_t i = 0; i < rowAnnotations.size(); i++) {
    rowAnnotations[i].beat = static_cast<float>(result->rows[i].beat);
    rowAnnotations[i].whereTheFeetAre.assign(
        StepParity::NUM_Foot, StepParity::INVALID_COLUMN);
  }
  for (size_t n = 0; n < notes.size(); n++) {
    const int row = result->noteRows[n];
    if (row < 0 || result->feet[n] == parity::Foot::NONE) {
      continue;
    }
    const int col = notes[n].col;
    // parity::Foot has the values of StepParity::Foot
    rowAnnotations[row].whereTheFeetAre[result->feet[n]] =
        static_cast<int8_t>(col);
    upNote[row] = upNote[row] || Contains(layout->upArrows, col);
    downNote[row] = downNote[row] || Contains(layout->downArrows, col);
  }

  static_assert(
      parity::TechCategoryCount <= 16,
      "NoteAnnotation::parityTechs is 16 bits");
  for (size_t i = 0; i < rowAnnotations.size(); i++) {
    NoteAnnotation& ann = rowAnnotations[i];
    ann.parityTechs = static_cast<uint16_t>(result->rows[i].techs);
    for (int t = 0; t < parity::TechCategoryCount; t++) {
      if (!(result->rows[i].techs >> t & 1)) {
        continue;
      }
      const TechCountsCategory cat = ToCategory(t);
      if (cat == TechCountsCategory_Invalid) {
        continue;
      }
      ann.tech.push_back(cat);
      if (cat == TechCountsCategory_Footswitches) {
        if (upNote[i]) {
          ann.tech.push_back(TechCountsCategory_UpFootswitches);
        }
        if (downNote[i]) {
          ann.tech.push_back(TechCountsCategory_DownFootswitches);
        }
      }
    }
    for (TechCountsCategory cat : ann.tech) {
      out[cat] += 1;
    }
  }

  // Mine-only rows go in between by beat, without feet.
  std::vector<NoteAnnotation> merged;
  merged.reserve(rowAnnotations.size() + result->mineRows.size());
  size_t mine = 0;
  for (NoteAnnotation& ann : rowAnnotations) {
    for (; mine < result->mineRows.size() &&
           result->mineRows[mine].beat < ann.beat;
         mine++) {
      merged.push_back(MineAnnotation(result->mineRows[mine]));
    }
    merged.push_back(std::move(ann));
  }
  for (; mine < result->mineRows.size(); mine++) {
    merged.push_back(MineAnnotation(result->mineRows[mine]));
  }
  annotations = std::move(merged);
  return true;
}

// dance-double goes to StepParity: libparity has a layout for it but doesn't
// support it. Its six categories are also set as libparity's tech bits.
bool AnalyzeWithStepParity(
    const NoteData& noteData, TimingData& timing, TechCounts& out,
    std::vector<NoteAnnotation>& annotations) {
  StepParity::StageLayout layout(
      StepsType_dance_double,
      {
          {0, 1},  // P1 Left
          {1, 0},  // P1 Down
          {1, 2},  // P1 Up
          {2, 1},  // P1 Right

          {3, 1},  // P2 Left
          {4, 0},  // P2 Down
          {4, 2},  // P2 Up
          {5, 1}   // P2 Right
      },
      {2, 6}, {1, 5}, {0, 3, 4, 7});
  StepParity::StepParityGenerator gen{&layout, &timing};
  if (!gen.analyzeNoteData(noteData)) {
    // false without rows is just an empty chart
    return gen.rows.empty();
  }
  TechCounts::CalculateTechCountsFromRows(gen.rows, &layout, out, annotations);
  for (NoteAnnotation& ann : annotations) {
    for (int t = 0; t < parity::TechCategoryCount; t++) {
      const TechCountsCategory cat = ToCategory(t);
      if (cat != TechCountsCategory_Invalid &&
          std::find(ann.tech.begin(), ann.tech.end(), cat) != ann.tech.end()) {
        ann.parityTechs |= 1 << t;
      }
    }
  }
  return true;
}

struct Job {
  std::weak_ptr<TechAnalysis> analysis;
  // a private copy: its notes are read from the simfile on this thread
  std::unique_ptr<Steps> chart;
  TimingData timing;
};

void RunJob(Job& job) {
  NoteData noteData;
  job.chart->GetNoteData(noteData);
  std::vector<NoteData> parts;
  if (!NoteDataUtil::SplitCompositeOrStackedNoteData(
          noteData, parts, job.chart->m_StepsType)) {
    parts.assign(1, noteData);
  }

  // The cached radar values know of steps, but none could be loaded.
  bool failed =
      noteData.IsEmpty() &&
      job.chart->GetRadarValues(PLAYER_1)[RadarCategory_TapsAndHolds] > 0;

  std::vector<TechCounts> counts(parts.size());
  std::vector<std::vector<NoteAnnotation>> annotations(parts.size());
  for (size_t i = 0; i < parts.size() && !failed; i++) {
    counts[i].Zero();
    if (job.chart->m_StepsType == StepsType_dance_double) {
      failed = !AnalyzeWithStepParity(
          parts[i], job.timing, counts[i], annotations[i]);
      continue;
    }
    const char* layoutName = LayoutName(parts[i].GetNumTracks());
    failed = layoutName == nullptr ||
             !Analyze(
                 layoutName, ToNotedata(parts[i], job.timing), counts[i],
                 annotations[i]);
  }
  if (std::shared_ptr<TechAnalysis> analysis = job.analysis.lock()) {
    std::lock_guard<std::mutex> lock(analysis->mutex);
    analysis->counts = std::move(counts);
    analysis->annotations = std::move(annotations);
    analysis->failed = failed;
    analysis->done = true;
  }
}

// One thread, started on first use; at exit it finishes the chart it is on.
class Worker {
 public:
  ~Worker() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
      jobs_.clear();
    }
    wake_.notify_all();
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  void Push(Job job) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!thread_.joinable()) {
      thread_ = std::thread([this] { Run(); });
    }
    jobs_.push_back(std::move(job));
    wake_.notify_one();
  }

 private:
  void Run() {
    for (;;) {
      Job job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
        if (stop_) {
          return;
        }
        job = std::move(jobs_.back());
        jobs_.pop_back();
      }
      if (!job.analysis.expired()) {
        RunJob(job);
      }
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Job> jobs_;
  bool stop_ = false;
  std::thread thread_;
};

}  // namespace

const char* TechCode(int tech) {
  return tech >= 0 && tech < parity::TechCategoryCount
             ? parity::TECH_INFO[tech].code
             : nullptr;
}

std::shared_ptr<TechAnalysis> QueueAnalysis(
    std::unique_ptr<Steps> chart, const TimingData& timing) {
  auto analysis = std::make_shared<TechAnalysis>();
  static Worker worker;
  worker.Push({analysis, std::move(chart), timing});
  return analysis;
}

bool SupportsStepsType(StepsType st) {
  switch (st) {
    case StepsType_dance_single:
    case StepsType_dance_couple:
    case StepsType_dance_double:
    case StepsType_dance_routine:
      return true;
    default:
      return false;
  }
}

}  // namespace LibParityAdapter
