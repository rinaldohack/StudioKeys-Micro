/* SPDX-License-Identifier: GPL-3.0-only
 * Long-run external-clock phase measured against independent wire pulse counts.
 * Use rational musical positions, not another copy of the firmware clock math.
 * The single patch has no step sequencer, so the two musical grids the clock really drives are the
 * ones measured: the beat grid (events_block's beat_pos / beat_n: the ARP LED's beat, the count-in) and
 * the arpeggiator's own grid. Every ARP rate the old per-track polymeter spread covered is swept as its
 * own run instead, so the denominator coverage is the same. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"
#include <math.h>

#ifndef AM_UP
#define AM_UP 1
#endif

/* the ARP rates under test: quarter, 16th, 32nd, quarter-triplet family and half (the old
 * P_SDIV / P_ARATE spreads of the four parts, now a rate sweep on the one patch) */
static const uint32_t RATES[] = {0u, 2u, 3u, 5u, 6u};
#define NRATES ((uint32_t)(sizeof RATES / sizeof RATES[0]))

static void drift_packet(uint32_t source, uint32_t status, uint32_t ms)
{
    fm1_ms = ms;
    if (source == 2u) um_byte(status);
    else midi_enqueue(0xFu | status << 8, source);
    events_block(CTL);
}
static void drift_setup(uint32_t source, uint32_t bpm, uint32_t arate)
{
    track_t *t = &trk[0];                            /* the single patch: the one track */
    ui_power_on(); memset(&midi_clock,0,sizeof midi_clock); memset(&um,0,sizeof um);
    mi_r=mi_w=0; midi_beat_samples=0; fm1_ms=0;
    song.g[G_CLOCK]=(int16_t)source; song.g[G_BPM]=(int16_t)bpm;
    events_block(CTL);
    set_engine_of(t,0); apply_preset_to(t,0); t->engine=t->eng_req;
    t->p[P_AMODE]=AM_UP; t->p[P_ARATE]=(int16_t)arate; t->p[P_ASWING]=0;
    drift_packet(source,0xFA,10);
    input_on(t,60,100); input_on(t,64,100);
    drift_packet(source,0xF8,10);
}
static double drift_beats(uint32_t div)
{
    static const double value[]={1.,.5,.25,.125,1./3.,1./6.,2.,4.,8.,16.};
    return value[div];
}
/* the beat grid's elapsed beats: whole crossings of beat_n plus the fractional beat still in beat_pos */
static double beat_phase(uint32_t beats)
{
    return (double)beats + (double)beat_pos / (double)beat_samples();
}
static int drift_run(uint32_t source, uint32_t bpm, uint32_t jitter, uint32_t interpolate, uint32_t arate)
{
    int bad=0; uint32_t beats=0,prev_beat;
    drift_setup(source,bpm,arate);
    track_t *t=&trk[0];
    uint32_t pulses=bpm*20u*24u;
    prev_beat=beat_n;
    for(uint32_t i=1;i<=pulses;i++) {
        static const int8_t noise[]={0,1,-1,1,0,-1,0,-1,1,-1,0,1,1,0,-1,0,1,-1};
        uint32_t at=10u+(uint32_t)((uint64_t)i*60000u/(bpm*24u));
        if(jitter) at=(uint32_t)((int32_t)at+noise[i%18u]);
        if(interpolate) while(fm1_ms+1u<at) { fm1_ms++; events_block(CTL); }
        drift_packet(source,0xF8,at);
        beats+=(beat_n+4u-prev_beat)&3u;             /* beat_n counts the bar: 0..3, one step a beat */
        prev_beat=beat_n;
    }
    {
        double expected=(double)pulses/24.;
        double beat=beat_phase(beats);
        double arp=(t->arp_idx+(double)t->arp_pos/div_samples(arate))*drift_beats(arate);
        double beat_ms=(beat-expected)*60000./bpm,arp_ms=(arp-expected)*60000./bpm;
        printf("source %u, %u BPM, jitter %u, interpolate %u, ARP rate %u: beat %.4f ms, ARP %.4f ms after 20 min\n",
               source,bpm,jitter,interpolate,arate,beat_ms,arp_ms);
        bad+=check("transport beat-grid phase stays within 2 ms of counted wire pulses",fabs(beat_ms)<2.);
        bad+=check("ARP phase stays within 2 ms without loop resets",fabs(arp_ms)<2.);
        bad+=check("the ARP rate and the held ARP chord are retained over the 20 minutes",
                   t->p[P_ARATE]==(int16_t)arate && t->nheld==2u);
    }
    bad+=check("long-run transport keeps running without input overflow",song.playing && !midi_in_overflow);
    return bad;
}
static int drift_tempo_edges(uint32_t source, uint32_t arate)
{
    int bad=0; uint32_t beats=0,prev_beat;
    drift_setup(source,120,arate);
    track_t *t=&trk[0];
    uint64_t us=10000u;
    prev_beat=beat_n;
    for(uint32_t i=1;i<=400u;i++) {
        uint32_t bpm=i<29u?120u:i<137u?97u:i<233u?240u:40u;
        us+=60000000u/(bpm*24u);
        drift_packet(source,0xF8,(uint32_t)(us/1000u));
        beats+=(beat_n+4u-prev_beat)&3u;
        prev_beat=beat_n;
    }
    {
        double beat=beat_phase(beats);
        double arp=(t->arp_idx+(double)t->arp_pos/div_samples(arate))*drift_beats(arate);
        bad+=check("tempo changes preserve the beat-grid phase against the wire pulse count",
                   fabs(beat-400./24.)*1500.<2.);
        bad+=check("tempo changes preserve ARP phase against wire pulse count",
                   fabs(arp-400./24.)*1500.<2.);
    }
    return bad;
}
static int drift_start_and_wrap(uint32_t source, uint32_t arate)
{
    int bad=0; uint32_t i;
    drift_setup(source,120,arate);
    transport_req=2; events_block(CTL);
    for(i=0;i<8u;i++) {
        fm1_ms=i?100u+(i-1u)*21u:100u;
        uint32_t status=i?0xF8u:0xFAu;
        if(source==2u) um_byte(status); else midi_enqueue(0xFu|status<<8,source);
    }
    events_block(CTL);
    bad+=check("Start and seven queued clocks enter the first ARP step before consuming progress",
               song.playing && trk[0].arp_idx==1u && trk[0].arp_pos==0u);
    drift_setup(source,120,arate);
    midi_clock.pos=midi_clock.rendered=0xFFFFFC18u;
    uint32_t idx=trk[0].arp_idx;
    drift_packet(source,0xF8,31u);
    bad+=check("musical counter wrap preserves forward track progress",
               midi_clock.pos==0u && trk[0].arp_pos>0u && trk[0].arp_idx==idx);
    return bad;
}

int main(void)
{
    int bad=drift_run(2,120,0,0,RATES[0])+drift_run(1,120,1,1,RATES[1])+drift_run(2,97,1,1,RATES[2])+
            drift_run(1,240,1,1,RATES[3])+drift_run(2,40,0,0,RATES[4])+
            drift_run(1,120,1,1,RATES[4]);
    for(uint32_t k=0;k<NRATES;k++) bad+=drift_tempo_edges(1u,RATES[k])+drift_tempo_edges(2u,RATES[k]);
    bad+=drift_start_and_wrap(1,RATES[1])+drift_start_and_wrap(2,RATES[1]);
    printf("MIDI LONG-RUN PHASE: %s\n",bad?"FAIL":"PASS");
    return bad!=0;
}
