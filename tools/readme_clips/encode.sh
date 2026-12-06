#!/bin/bash
# encode.sh <name> <start s> <length s>: raw/<name>.mp4 -> <name>.mp4 (H.264, 1920x1080, 60 fps, no audio: the full-quality
# video, uploaded under the README clip) and <name>.avif (the clip itself: an animated AVIF of one loop, 960x540, 30 fps,
# AV1 by libaom), then the AVIF checked (check_clip.py) against the frames it was made from: that check's status is the script's.
# See tools/readme_clips/README.md for why AVIF and these settings.
# Environment: FFMPEG (ffmpeg, with libx264, libaom and libzimg), CLIPS (the folder with raw/, default .), SRC (the raw's name when
# not <name>), AVIF_ONLY=1 (keep <name>.mp4, make the AVIF from it: the recordings are not kept after a clip is cut, so start and
# length are not used), VF (filters before the rate and the scaling, e.g. a fade; not with AVIF_ONLY, the MP4 has it),
# AVIF_MB (the AVIF's size limit in 10^6 bytes, default limits.json's for the clip's game: 6.5, 9 for mw2 and ghosts), AVIF_CRF (unset: the lowest crf that fits the limit is searched, see below; set: the
# first crf tried, raised by 1 until it fits),
# AVIF_W, AVIF_H (960, 540), AVIF_FPS (30), AVIF_CPU (4: libaom's speed of the final encode, the search runs at 6; 2 saves another 5% for
# six times the time), AVIF_THREADS (8),
# MATRIX (470bg: the colour matrix of the recording, zscale's name for what Android's screenrecord writes),
# TARGET_MB, MAXRATE, CRF, W, H (the MP4's: 9.3 MB, which keeps it under the 10 MB GitHub's web editor takes, derived from it, 23, 1920x1080).
set -e
T=$(cd "$(dirname "$0")" && pwd)
F=${FFMPEG:-ffmpeg}
PY=${PYTHON:-python}
cd "${CLIPS:-.}"
n=$1; ss=$2; t=$3
if [ -n "$AVIF_ONLY" ]; then
  src=$n.mp4; cut=(); pre=
else
  src=raw/${SRC:-$n}.mp4; cut=(-ss "$ss" -t "$t"); pre=${VF:+$VF,}
  MR=${MAXRATE:-$(awk "BEGIN{printf \"%d\", ${TARGET_MB:-9.3}*8000/$t}")k}
  "$F" -v error -y "${cut[@]}" -i "$src" -an -vf "${pre}fps=60,scale=${W:-1920}:${H:-1080}:flags=lanczos,format=yuv420p" -c:v libx264 -preset slow -crf ${CRF:-23} -maxrate $MR -bufsize $(awk "BEGIN{printf \"%d\", ${MR%k}*2}")k -profile:v high -movflags +faststart $n.mp4 </dev/null
fi
# BT.601 data (a recording's) is converted to BT.709, the matrix every browser assumes for an AVIF labelled so: only the
# matrix, the primaries and the transfer stay what they are (an AVIF with 601 data labelled 709 has its green 2.6 levels low).
vf="${pre}fps=${AVIF_FPS:-30},zscale=w=${AVIF_W:-960}:h=${AVIF_H:-540}:filter=lanczos:matrixin=${MATRIX:-470bg}:matrix=709:primariesin=709:primaries=709:transferin=709:transfer=709:rangein=limited:range=limited,format=yuv420p"
limit=$(awk "BEGIN{printf \"%d\", ${AVIF_MB:-$("$PY" "$T/check_clip.py" --print-limit "$n.avif")}*1000000}")
cpu=${AVIF_CPU:-4}
aom() {  # aom <crf> <cpu-used>: the AVIF at that crf and speed; sets size
  "$F" -v error -y "${cut[@]}" -i "$src" -an -vf "$vf" -colorspace bt709 -color_primaries bt709 -color_trc bt709 -color_range tv \
    -c:v libaom-av1 -crf $1 -b:v 0 -cpu-used $2 -row-mt 1 -threads ${AVIF_THREADS:-8} -f avif $n.avif </dev/null
  size=$(wc -c < $n.avif)
  echo "$n.avif: crf $1, cpu-used $2, $size bytes"
}
crf=$AVIF_CRF
if [ -z "$crf" ]; then
  # The quality a size limit leaves is the lowest crf that fits it: the clips' sizes at one crf differ by 6 times (a dark scene at crf 26 is
  # 2 MB, MW2's sea 9). The search runs at the fast speed, jumping by the size's distance from the limit (a crf is about 9% of the size),
  # and the final encode, which is about 7% bigger at the same crf, starts one finer than the crf that fit with that 7% in hand.
  crf=6
  while :; do
    aom $crf 6
    [ $((size * 107 / 100)) -le $limit ] && break
    crf=$((crf + $(awk "BEGIN{print int(log($size * 1.07 / $limit) / 0.09) + 1}")))
    [ $crf -le 50 ] || { echo "encode.sh: over $limit bytes even at crf 50" >&2; exit 1; }
  done
  crf=$((crf - 1))
fi
while :; do
  aom $crf $cpu
  [ "$size" -le "$limit" ] && break
  crf=$((crf + 1))
  [ $crf -le 50 ] || { echo "encode.sh: over $limit bytes even at crf 50" >&2; exit 1; }
done
ls -l $n.mp4 $n.avif </dev/null
if [ -n "$AVIF_ONLY" ]; then
  "$PY" "$T/check_clip.py" $n.avif $n.mp4 --ffmpeg "$F"
else
  "$PY" "$T/check_clip.py" $n.avif "$src" --ss "$ss" --t "$t" --vf "$VF" --ffmpeg "$F"
fi
