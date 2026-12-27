"""Turns pyatv 0.18 into a stand-in AirPlay 1 sender the player can take.

pyatv offers this receiver L16 where upstream's setup expects ALAC, so each
packet goes out as an uncompressed ALAC frame. It also reads the clock once,
before its RTSP requests, and from then on stamps its sync packets with that
moment plus the frames sent. Every reply that is slow to come makes all of the
audio later by that much, for the whole stream; past about 1.2 s it all arrives
after its play time. A sync packet has to say what plays at the NTP time in it,
so the clock is read again when the first packet is about to go.

STAND_IN_STALL=s      wait s seconds before the first packet (a slow start)
STAND_IN_OLD_TIMING=1 keep pyatv's timing, to show what the stall does to it
"""
import asyncio
import os

from pyatv.auth.hap_pairing import NO_CREDENTIALS
from pyatv.protocols import raop
from pyatv.protocols.airplay.utils import AirPlayMajorVersion
from pyatv.protocols.raop import stream_client, timing
from pyatv.protocols.raop.protocols import airplayv1

CHANNEL_PAIR, NOT_COMPRESSED, END = 1, 1, 7


def alac_frame(pcm):
    header = CHANNEL_PAIR << 20 | NOT_COMPRESSED  # 23 bits
    bits = 23 + 8 * len(pcm) + 3
    value = (header << 8 * len(pcm) | int.from_bytes(pcm, "big")) << 3 | END
    pad = -bits % 8
    return (value << pad).to_bytes((bits + pad) // 8, "big")


def apply():
    plain_send = airplayv1.AirPlayV1.send_audio_packet
    plain_stream = stream_client.StreamClient._stream_data

    async def send_alac(self, transport, rtp_header, audio):
        return await plain_send(self, transport, rtp_header, alac_frame(audio))

    async def stream_on_time(self, source, transport):
        await asyncio.sleep(float(os.environ.get("STAND_IN_STALL", "0")))
        context = self.context
        late = timing.ntp2ts(timing.ntp_now(), context.sample_rate) - context.head_ts
        old = os.environ.get("STAND_IN_OLD_TIMING") == "1"
        if not old:
            # Both move, so the RTP times stay what FLUSH announced.
            context.start_ts += late
            context.head_ts += late
        print("stand-in: first packet %.2f s after pyatv read its clock, %s"
              % (late / context.sample_rate, "kept" if old else "read again"), flush=True)
        await plain_stream(self, source, transport)

    raop.get_protocol_version = lambda service, preferred: AirPlayMajorVersion.AirPlayV1
    raop.extract_credentials = lambda service: NO_CREDENTIALS
    airplayv1.AirPlayV1.send_audio_packet = send_alac
    stream_client.StreamClient._stream_data = stream_on_time
