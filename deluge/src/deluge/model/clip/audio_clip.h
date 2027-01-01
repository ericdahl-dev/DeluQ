/*
 * Copyright © 2019-2023 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "definitions_cxx.hpp"
#include "gui/views/audio_clip_view.h"
#include "gui/waveform/waveform_render_data.h"
#include "model/clip/clip.h"
#include "model/sample/sample_controls.h"
#include "model/sample/sample_holder_for_clip.h"
#include "model/sample/sample_playback_guide.h"
#include "model/song/song.h"
#include "processing/audio_output.h"
#include "util/d_string.h"

class VoiceSample;
class SampleRecorder;
class ModelStackWithTimelineCounter;

class AudioClip final : public Clip {
public:
	AudioClip();
	~AudioClip() override;
	void processCurrentPos(ModelStackWithTimelineCounter* modelStack, uint32_t ticksSinceLast) override;
	void expectNoFurtherTicks(Song* song, bool actuallySoundChange = true) override;
	Error clone(ModelStackWithTimelineCounter* modelStack, bool shouldFlattenReversing = false) const override;
	void render(ModelStackWithTimelineCounter* modelStack, std::span<q31_t> output, int32_t amplitude,
	            int32_t amplitudeIncrement, int32_t pitchAdjust);
	void detachFromOutput(ModelStackWithTimelineCounter* modelStack, bool shouldRememberDrumName,
	                      bool shouldDeleteEmptyNoteRowsAtEndOfList = false, bool shouldRetainLinksToSounds = false,
	                      bool keepNoteRowsWithMIDIInput = true, bool shouldGrabMidiCommands = false,
	                      bool shouldBackUpExpressionParamsToo = true) override;
	bool renderAsSingleRow(ModelStackWithTimelineCounter* modelStack, TimelineView* editorScreen, int32_t xScroll,
	                       uint32_t xZoom, RGB* image, uint8_t occupancyMask[], bool addUndefinedArea,
	                       int32_t noteRowIndexStart = 0, int32_t noteRowIndexEnd = 2147483647, int32_t xStart = 0,
	                       int32_t xEnd = kDisplayWidth, bool allowBlur = true, bool drawRepeats = false) override;
	Error claimOutput(ModelStackWithTimelineCounter* modelStack) override;
	void loadSample(Song* song, bool mayActuallyReadFile); // DeluQ patch 0121: the song it is in
	bool wantsToBeginLinearRecording(Song* song) override;
	bool isAbandonedOverdub() override;
	void finishLinearRecording(ModelStackWithTimelineCounter* modelStack, Clip* nextPendingLoop,
	                           int32_t buttonLatencyForTempolessRecord) override;
	Error beginLinearRecording(ModelStackWithTimelineCounter* modelStack, int32_t buttonPressLatency) override;
	void quantizeLengthForArrangementRecording(ModelStackWithTimelineCounter* modelStack, int32_t lengthSoFar,
	                                           uint32_t timeRemainder, int32_t suggestedLength,
	                                           int32_t alternativeLongerLength) override;

	// we can only do in place overdubs if input monitoring is on right now, recording input seperately might come later
	// if we're in rows mode then use the old cloning method instead
	bool shouldCloneForOverdubs() override { return ((AudioOutput*)output)->mode != AudioOutputMode::looper; };
	Clip* cloneAsNewOverdub(ModelStackWithTimelineCounter* modelStack, OverDubType newOverdubNature) override;
	int64_t getSamplesFromTicks(int32_t ticks);
	void unassignVoiceSample(bool wontBeUsedAgain);
	void resumePlayback(ModelStackWithTimelineCounter* modelStack, bool mayMakeSound = true) override;
	Error changeOutput(ModelStackWithTimelineCounter* modelStack, Output* newOutput);
	Error setOutput(ModelStackWithTimelineCounter* modelStack, Output* newOutput,
	                AudioClip* favourClipForCloningParamManager = nullptr);
	RGB getColour();
	bool currentlyScrollableAndZoomable() override;
	void getScrollAndZoomInSamples(int32_t xScroll, int32_t xZoom, int64_t* xScrollSamples, int64_t* xZoomSamples);
	void clear(Action* action, ModelStackWithTimelineCounter* modelStack, bool clearAutomation,
	           bool clearSequenceAndMPE) override;
	bool getCurrentlyRecordingLinearly() override;
	void abortRecording() override;
	void setupPlaybackBounds();
	uint64_t getCullImmunity();
	void posReachedEnd(ModelStackWithTimelineCounter* modelStack) override;
	void copyBasicsFrom(Clip const* otherClip) override;
	bool willCloneOutputForOverdub() override { return overdubsShouldCloneOutput; }
	void setSampleMarker(uint64_t& marker, uint64_t position);
	void sampleZoneChanged(ModelStackWithTimelineCounter const* modelStack);
	int64_t getNumSamplesTilLoop(ModelStackWithTimelineCounter* modelStack);
	void setPos(ModelStackWithTimelineCounter* modelStack, int32_t newPos, bool useActualPosForParamManagers) override;
	/// Return true if successfully shifted, as clip cannot be shifted past beginning
	bool shiftHorizontally(ModelStackWithTimelineCounter* modelStack, int32_t amount, bool shiftAutomation,
	                       bool shiftSequenceAndMPE) override;

	Error readFromFile(Deserializer& reader, Song* song) override;
	void writeDataToFile(Serializer& writer, Song* song) override;
	char const* getXMLTag() override { return "audioClip"; }
	int32_t nextSampleRestartPos = 0;
	SampleControls sampleControls;

	SampleHolderForClip sampleHolder;

	VoiceSample* voiceSample;

	SamplePlaybackGuide guide;

	String outputNameWhileLoading; // Only valid while loading
	bool endsAreInTheFile = false; // DeluQ patch 0101: until its sample is loaded: saved amid the take it has
	bool waitsForItsTake = false;  // DeluQ patch 0101: only while loading, too: its recording goes on in the song that plays
	// DeluQ patch 0121 begin: likewise until its sample is loaded: what its song, saved amid the take, couldn't know yet
	enum class Take : uint8_t {
		NOTHING_MORE,
		LOOP,        // It is as many rounds long as were recorded
		ARRANGEMENT, // It and its place in the arrangement are as long as the take
		SETS_TEMPO,  // The song's tempo and its length come from the take's
		ANOTHERS_CLOCK, // No steady tempo to work out its length by
	};
	Take take = Take::NOTHING_MORE;
	int32_t takeRound = 0; // As long as the clip was before, in ticks
	String overdubPath;    // An overdub in place, if it became whole; the sample is what the clip had before
	String overdubOver;    // That one: with another by now the overdub is no longer the clip's
	void itsSongIsAboutToBeWritten();
	void giveUpRecording(bool keepsWhatASongHas);
	void stopRecordingWithTheSong();
	void takeSetTheTempo(Song const& song);
	// DeluQ patch 0121 end

	WaveformRenderData renderData;
	// TODO: For looping without monitoring we'll need a second recorder plus maybe a second sample player?
	SampleRecorder* recorder; // Will be set to NULL right at the end of the loop's recording, even though the
	                          // SampleRecorder itself will usually persist slightly longer
	int32_t attack;

	VoicePriority voicePriority;

	bool doingLateStart;
	bool maySetupCache;

	/// What prefetchClustersAhead() last prefetched beyond, and the prefetch list it left, so it can skip its walk
	/// through the Sample (in SDRAM) until one of them changes
	Cluster const* prefetchedAheadOf = nullptr;
	uint32_t prefetchGenerationSeen = 0;

	bool renderSidebar(uint32_t whichRows = 0, RGB image[][kDisplayWidth + kSideBarWidth] = nullptr,
	                   uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth] = nullptr) override {
		return audioClipView.renderSidebar(whichRows, image, occupancyMask);
	};

	ParamManagerForTimeline* getCurrentParamManager() override;

	bool isEmpty(bool displayPopup = true) override;

protected:
	bool cloneOutput(ModelStackWithTimelineCounter* modelStack) override;

private:
	// DeluQ patch 0121 begin
	enum class Overdub { SETTLED, NOT_THERE, ASK_AGAIN };
	Overdub loadOverdub(Song* song, bool mayActuallyReadFile);
	void becomeAsItsTakeLeftIt(Song* song);
	int64_t lengthByItsSamples(Song* song);
	void takeBrokeOff(SampleRecorder const& ended, bool keepsWhatASongHas);
	void goOnInTime();
	void noteTheTakesEnd(hosted::TakeEnd::State state, uint64_t tempo = 0);
	[[nodiscard]] bool isAmidATakeWithAFile() const;
	Take whatTheTakeDecides();
	std::pair<ClipInstance*, ClipInstance*> placeInTheArrangement();
	Take takeAsTheSaveBegan = Take::NOTHING_MORE; // Only while its song is written
	int32_t lengthToWrite = 0;                    // Likewise
	int32_t getLengthToWrite() const override { return lengthToWrite; }
	// DeluQ patch 0121 end
	AudioClip* nextClipInSection;
	void removeClipFromSection(AudioClip* clip);
	void detachAudioClipFromOutput(Song* song, bool shouldRetainLinksToOutput, bool shouldTakeParamManagerWith = false);
	LoopType getLoopingType(ModelStackWithTimelineCounter const* modelStack);
	LoopType getLoopingType(bool clipContinuesAtEnd);
	void prefetchClustersAhead(Sample* sample);
	void handleReadFailure(); // DeluQ patch 0166
	void clearSample(Action* action);
	/// Priority for loading our Clusters - see ClusterPriority::forAudioClip()
	[[nodiscard]] int32_t getClusterPriority() const;
};
