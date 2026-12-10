package com.megaboreal.remote.domain.media;

/**
 * A WebRTC signaling message exchanged between the remote client (browser),
 * the Java backend and the native media engine. Carries SDP blobs and ICE
 * candidates only — never media.
 *
 * @param kind       OFFER, ANSWER or ICE (direction depends on context)
 * @param sdp        SDP blob for OFFER/ANSWER; null for ICE
 * @param candidate  ICE candidate string for ICE; null otherwise
 * @param sdpMid     SDP mid for trickle ICE
 * @param sdpMLineIndex SDP m-line index for trickle ICE
 */
public record WebRtcSignal(String kind, String sdp, String candidate,
                           String sdpMid, Integer sdpMLineIndex) {

    public static WebRtcSignal offer(String sdp) {
        return new WebRtcSignal("OFFER", sdp, null, null, null);
    }

    public static WebRtcSignal answer(String sdp) {
        return new WebRtcSignal("ANSWER", sdp, null, null, null);
    }

    public static WebRtcSignal ice(String candidate, String sdpMid, Integer sdpMLineIndex) {
        return new WebRtcSignal("ICE", null, candidate, sdpMid, sdpMLineIndex);
    }
}
