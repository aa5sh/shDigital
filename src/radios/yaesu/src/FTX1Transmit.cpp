// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "shdigi/core/TxAudioLevel.hpp"
#include <algorithm>
#include <cmath>

namespace shdigi::yaesu {
namespace {
constexpr qint64 freshness = 2500000000LL;
bool fresh(qint64 at, qint64 now) { return at >= 0 && now >= at && now-at <= freshness; }
}
bool FTX1Session::txBusy() const {
  return txState_ != WaveformTransmitState::idle && txState_ != WaveformTransmitState::complete && txState_ != WaveformTransmitState::fault;
}
bool FTX1Session::waveformTransmitAvailable() const {
  return state_ == RadioConnectionState::ready && !options_.audioOutputId.empty() && endpoints_->outputAvailable();
}
bool FTX1Session::feedbackFresh(qint64 now) const {
  return fresh(alc_.at,now) && fresh(swr_.at,now) && fresh(powerAt_,now) && fresh(forward_.at,now);
}
std::string FTX1Session::transmitReadiness(const TxSafetySnapshot& required) const {
  const auto now=clock_().second;
  const auto& route=required.route;
  const int rx=route.receiver=="sub" ? 1 : 0;
  if (!waveformTransmitAvailable()) return "FTX-1 TX needs a saved, available USB output device";
  if (txBusy() || !rxRestored_) return "FTX-1 is still restoring receive";
  if (route.radio!="yaesu.ftx1" || (route.receiver!="main" && route.receiver!="sub") ||
      route.vfoOrSlice!=(rx ? "B" : "A") || !required.payloadReady || !required.clockHealthy ||
      !amateurEmissionAllowed(route.dialFrequencyHz,route.audioFrequencyHz,route.mode))
    return "FTX-1 TX requires a valid message, healthy UTC clock and amateur-band emission";
  if (!fresh(frequencyAt_[rx],now) || !fresh(modeAt_[rx],now) ||
      frequencies_[rx]!=route.dialFrequencyHz || !fresh(txVfo_.at,now) || !fresh(ptt_.at,now))
    return "FTX-1 dial/mode/TX VFO/PTT readback is stale or the selected dial changed";
  if (ptt_.value) return "FTX-1 is already transmitting";
  if (!fresh(usbInput_.at,now) || usbInput_.value!=1)
    return "FTX-1: set RADIO SETTING / MODE DATA / MOD SOURCE to USB";
  if (!fresh(dataShift_.at,now) || dataShift_.value!=1500)
    return "FTX-1: set MODE DATA / DATA SHIFT (SSB) to 1500 Hz";
  if (!feedbackFresh(now)) return "FTX-1 ALC/SWR/power readbacks are stale";
  // FTX-1 raw reference values inherited from the Xojo baseline, not Icom scales.
  if (alc_.value>=64) return "FTX-1 ALC is high; reduce TX audio on the application/radio";
  if (swr_.value>89) return "FTX-1 SWR exceeds 2:1";
  return {};
}
bool FTX1Session::startTransmitWaveform(std::span<const float> samples, std::uint32_t rate,
    double gain, const TxSafetySnapshot& requirements, std::int64_t epoch, bool partial) {
  txError_=transmitReadiness(requirements);
  if (!txError_.empty()) return false;
  const auto [utc,mono]=clock_();
  if (rate!=12000 || samples.empty() || samples.size()>static_cast<std::size_t>(maximumTransmitNanoseconds(requirements.route.mode)/1000000000LL*12000) || !std::isfinite(gain) || gain<0 || gain>1 ||
      options_.outputLatencyMilliseconds<0 || options_.outputLatencyMilliseconds>500) {
    txError_="Invalid FTX-1 waveform, gain or output latency"; return false;
  }
  for (float sample:samples) if (!std::isfinite(sample) || std::abs(sample)>1) {
    txError_="Invalid FTX-1 PCM sample"; return false;
  }
  const auto& route=requirements.route;
  const auto waveformAudio=requirements.waveformAudioFrequencyHz ? requirements.waveformAudioFrequencyHz : route.audioFrequencyHz;
  const auto shiftedDial=static_cast<std::int64_t>(route.dialFrequencyHz)+route.audioFrequencyHz-waveformAudio;
  if (waveformAudio<200 || waveformAudio>3000 || shiftedDial<30000 || shiftedDial>470000000 ||
      !amateurEmissionAllowed(static_cast<std::uint64_t>(shiftedDial),waveformAudio,route.mode)) {
    txError_="Invalid FTX-1 fake-it audio frequency"; return false;
  }
  if (!epoch) epoch=utc;
  const qint64 duration=static_cast<qint64>(samples.size())*1000000000LL/12000;
  if (epoch>utc+2000000000LL || (utc>epoch && utc-epoch>=(partial ? duration : 100000000LL))) {
    txError_="FTX-1 slot expired or is too far in the future"; return false;
  }
  QString error;
  if (!endpoints_->beginOutput(error)) { txError_=error.toStdString(); return false; }
  txRequirements_=requirements; txReceiver_=requirements.route.receiver=="sub" ? 1 : 0;
  savedTxVfo_=txVfo_.value; savedMode_=modes_[txReceiver_];
  txDialHz_=static_cast<std::uint64_t>(shiftedDial); fakeShift_=txDialHz_!=route.dialFrequencyHz;
  txSamples_.assign(samples.begin(),samples.end()); txCursor_=0; txGain_=gain;
  txEpoch_=epoch; txPartial_=partial; txClockOffset_=utc-mono; txClockHealthAt_=txLastTick_=mono;
  txClockHealthy_=true; txConfirmed_=txQueried_=0; rxRestored_=false;
  restoringRoute_=awaitingRxAudio_=outputWritten_=false;
  txState_=WaveformTransmitState::confirmingRoute; txDeadline_=mono+2000000000LL;
  commands_.clear();
  commands_.push_back(txReceiver_ ? "FT1;" : "FT0;");
  if (fakeShift_) commands_.push_back(dialCommand(txDialHz_));
  commands_.push_back(txReceiver_ ? "MD1C;" : "MD0C;");
  poll(); txTimer_.start(); return true;
}
bool FTX1Session::setTransmitAudioGain(double gain) {
  if (!txBusy() || !std::isfinite(gain) || gain<0 || gain>1) return false;
  txGain_=gain; return true;
}
void FTX1Session::refreshTransmitClockHealth(bool healthy) {
  txClockHealthy_=healthy; txClockHealthAt_=clock_().second;
}
void FTX1Session::haltTransmitWaveform() { if (txBusy()) stopTransmit(); }
void FTX1Session::resetTransmit() {
  txTimer_.stop(); endpoints_->stopOutput(); txSamples_.clear(); txCursor_=0;
  txState_=WaveformTransmitState::idle; txError_.clear();
  rxRestored_=true; keyMayBeActive_=false; restoringRoute_=awaitingRxAudio_=outputWritten_=false;
  txDialHz_=0; fakeShift_=false;
  txVfo_=ptt_=usbInput_=dataShift_=alc_=swr_=powerHead_=forward_=Reading{};
  frequencyAt_={-1,-1}; modeAt_={-1,-1}; modes_={-1,-1}; frequencies_={}; powerAt_=-1;
}
QByteArray FTX1Session::dialCommand(std::uint64_t hz) const {
  return QByteArray(txReceiver_ ? "FB" : "FA")+QByteArray::number(static_cast<qulonglong>(hz)).rightJustified(9,'0')+';';
}
void FTX1Session::txQueryWritten(const QByteArray& cmd) {
  if (!txBusy()) return;
  if (cmd=="TX0;" || cmd=="TX1;") { txQueried_&=~pttBit; txConfirmed_&=~pttBit; }
  if (cmd=="FT;") txQueried_|=vfoBit;
  if (cmd==(txReceiver_ ? "FB;" : "FA;")) txQueried_|=frequencyBit;
  if (cmd==(txReceiver_ ? "MD1;" : "MD0;")) txQueried_|=modeBit;
  if (cmd=="EX010413;") txQueried_|=usbBit;
  if (cmd=="EX010418;") txQueried_|=shiftBit;
  if (cmd=="TX;") txQueried_|=pttBit;
  if (cmd=="RM4;") txQueried_|=alcBit;
  if (cmd=="RM6;") txQueried_|=swrBit;
  if (cmd=="PC;") txQueried_|=powerBit;
  if (cmd=="RM5;") txQueried_|=forwardBit;
}
void FTX1Session::txReadback(unsigned bit) {
  if (txBusy() && (txQueried_&bit)) txConfirmed_|=bit;
}
bool FTX1Session::txWrite(const QByteArray& cmd) {
  txQueryWritten(cmd);
  if (cmd=="TX1;") keyMayBeActive_=true;
  return endpoints_->writeCat(cmd);
}
bool FTX1Session::txRouteMatches() const {
  const auto now=clock_().second;
  return fresh(txVfo_.at,now) && txVfo_.value==(restoringRoute_ ? savedTxVfo_ : txReceiver_) &&
    fresh(frequencyAt_[txReceiver_],now) &&
    frequencies_[txReceiver_]==(restoringRoute_ ? txRequirements_.route.dialFrequencyHz : txDialHz_) &&
    fresh(modeAt_[txReceiver_],now) && modes_[txReceiver_]==(restoringRoute_ ? savedMode_ : 12) &&
    fresh(usbInput_.at,now) && usbInput_.value==1 && fresh(dataShift_.at,now) && dataShift_.value==1500;
}
void FTX1Session::stopTransmit(std::string reason) {
  if (!txBusy()) return;
  if (!reason.empty() && txError_.empty()) txError_=std::move(reason);
  if (txState_==WaveformTransmitState::stopping) return;
  endpoints_->stopOutput(); txSamples_.clear(); commands_.clear();
  txState_=WaveformTransmitState::stopping; txConfirmed_=txQueried_=0;
  restoringRoute_=awaitingRxAudio_=false;
  txDeadline_=clock_().second+1500000000LL;
  txNextUnkey_=clock_().second+300000000LL;
  commands_.push_back("TX0;"); commands_.push_back("TX;");
}
void FTX1Session::serviceTransmit() {
  if (!txBusy()) return;
  const auto [utc,now]=clock_();
  if (txState_==WaveformTransmitState::stopping) {
    if (now>=txDeadline_) {
      txError_ += txError_.empty() ? "" : "; ";
      txError_ += "FTX-1 RX restoration timed out; PTT/route/audio is unconfirmed";
      // Release resources through fail(), preserving the terminal explanation.
      const auto error=QString::fromStdString(txError_);
      fail(error); return;
    }
    if (!restoringRoute_ && (txConfirmed_&pttBit) && !ptt_.value) {
      keyMayBeActive_=false; restoringRoute_=true; txConfirmed_=txQueried_=0;
      commands_.clear(); commands_.push_back(savedTxVfo_ ? "FT1;" : "FT0;");
      if (fakeShift_) commands_.push_back(dialCommand(txRequirements_.route.dialFrequencyHz));
      const char mode=savedMode_<10 ? '0'+savedMode_ : 'A'+savedMode_-10;
      commands_.push_back(QByteArray(txReceiver_ ? "MD1" : "MD0")+mode+';');
      poll(); txDeadline_=now+3000000000LL;
    } else if (!restoringRoute_ && now>=txNextUnkey_ && commands_.empty()) {
      commands_.push_back("TX0;"); commands_.push_back("TX;"); txNextUnkey_=now+300000000LL;
    }
    const unsigned restoredBits=vfoBit|frequencyBit|modeBit|usbBit|shiftBit|pttBit;
    if (restoringRoute_ && !awaitingRxAudio_ && (txConfirmed_&restoredBits)==restoredBits &&
        txRouteMatches() && !ptt_.value) {
      awaitingRxAudio_=true; txRestoreAt_=now; discontinuity_=true;
    }
    if (awaitingRxAudio_ && lastAudio_>txRestoreAt_ && lastAudioMono_>=txRestoreAt_ && !ptt_.value && txRouteMatches()) {
      rate_=0; expectedMono_=0; discontinuity_=true;
      rxRestored_=true; txState_=txError_.empty() ? WaveformTransmitState::complete : WaveformTransmitState::fault;
      txTimer_.stop(); commands_.clear(); poll();
    }
    return;
  }
  if (!txClockHealthy_ || now<txLastTick_ || std::abs((utc-now)-txClockOffset_)>100000000LL ||
      now-txClockHealthAt_>750000000LL) { stopTransmit("FTX-1 UTC clock unhealthy or clock health is stale"); return; }
  const auto tickGap=now-txLastTick_; txLastTick_=now;
  if (!feedbackFresh(now) || alc_.value>=64 || swr_.value>89) {
    stopTransmit(!feedbackFresh(now) ? "FTX-1 TX meter readbacks are stale" :
      alc_.value>=64 ? "FTX-1 ALC high; reduce TX audio" : "FTX-1 SWR exceeds 2:1"); return;
  }
  if (txState_==WaveformTransmitState::confirmingRoute) {
    if (now>=txDeadline_) { stopTransmit("FTX-1 transmit route confirmation timed out"); return; }
    const unsigned all=vfoBit|frequencyBit|modeBit|usbBit|shiftBit|pttBit|alcBit|swrBit|powerBit|forwardBit;
    if ((txConfirmed_&all)!=all || !txRouteMatches() || ptt_.value) return;
    const qint64 elapsed=std::max<qint64>(0,utc+options_.outputLatencyMilliseconds*1000000LL-txEpoch_);
    if ((!txPartial_ && elapsed>100000000LL) || elapsed*12000/1000000000LL>=static_cast<qint64>(txSamples_.size())) {
      stopTransmit("FTX-1 slot expired during route preparation"); return;
    }
    txState_=WaveformTransmitState::keying; txConfirmed_=txQueried_=0;
    commands_.clear(); commands_.push_back("TX1;"); commands_.push_back("TX;");
    txDeadline_=now+1000000000LL; return;
  }
  if (txState_==WaveformTransmitState::keying) {
    if (now>=txDeadline_ && (!(txConfirmed_&pttBit) || !ptt_.value)) { stopTransmit("FTX-1 PTT confirmation timed out"); return; }
    if (!txRouteMatches()) { stopTransmit("FTX-1 TX route changed while keying"); return; }
    if (!(txConfirmed_&pttBit) || !ptt_.value || !fresh(ptt_.at,now)) return;
    const qint64 latency=options_.outputLatencyMilliseconds*1000000LL;
    if (utc+latency<txEpoch_) return;
    const qint64 elapsed=std::max<qint64>(0,utc+latency-txEpoch_);
    txCursor_=static_cast<std::size_t>(elapsed*12000/1000000000LL);
    if ((!txPartial_ && elapsed>100000000LL) || txCursor_>=txSamples_.size()) {
      stopTransmit("FTX-1 slot expired during PTT confirmation"); return;
    }
    txFirstCursor_=txCursor_; txStreamStarted_=now;
    txDrainDeadline_=now+static_cast<qint64>(txSamples_.size()-txCursor_)*1000000000LL/12000+latency+500000000LL;
  }
  if (txState_!=WaveformTransmitState::streaming && txState_!=WaveformTransmitState::keying) return;
  if (!txRouteMatches() || !fresh(ptt_.at,now) || !ptt_.value) { stopTransmit("FTX-1 PTT or route changed during TX"); return; }
  if (tickGap>100000000LL && outputWritten_) { stopTransmit("FTX-1 audio pacing deadline missed"); return; }
  if (endpoints_->outputUnderrun() && txCursor_<txSamples_.size() && outputWritten_) {
    stopTransmit("FTX-1 USB output underrun"); return;
  }
  if (txCursor_==txSamples_.size()) {
    if (endpoints_->outputQueuedFrames()==0 && now>=txDrainDeadline_-500000000LL) stopTransmit();
    else if (now>=txDrainDeadline_) stopTransmit("FTX-1 USB output did not drain");
    return;
  }
  // Keep no more than the endpoint's lead ahead (40 ms on desktop). A late
  // event never sends a waveform backlog.
  const qint64 lead=std::max<qint64>(480,endpoints_->outputLeadFrames());
  const auto queued=endpoints_->outputQueuedFrames();
  if (queued<0 || queued>lead*3/2) { stopTransmit("FTX-1 USB queue depth invalid"); return; }
  if (now>=txDrainDeadline_) { stopTransmit(outputWritten_ ? "FTX-1 USB output stalled" : "FTX-1 USB output accepted no audio"); return; }
  const qint64 ahead=(now-txStreamStarted_)*12000/1000000000LL+lead-static_cast<qint64>(txCursor_-txFirstCursor_);
  const qint64 count=std::min<qint64>({lead/2,lead-queued,ahead,endpoints_->outputCapacityFrames(),
                                    static_cast<qint64>(txSamples_.size()-txCursor_)});
  if (count<=0) return;
  std::vector<float> chunk(count);
  for (qint64 i=0;i<count;++i) chunk[i]=static_cast<float>(txSamples_[txCursor_+i]*txGain_);
  if (!endpoints_->writeOutput(chunk)) { stopTransmit("FTX-1 USB output write failed"); return; }
  txCursor_+=count; outputWritten_=true; txState_=WaveformTransmitState::streaming;
}
} // namespace shdigi::yaesu
