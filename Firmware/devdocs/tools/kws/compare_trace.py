"""Compare the device/host detector's score trace with the Python reference: compare_trace.py <ref.json> <got.json>"""
import json
import sys

ref = json.load(open(sys.argv[1]))
got = json.load(open(sys.argv[2]))
if ref["hops"] != got["hops"]:
    print("FRAME INDICES DIFFER:", ref["hops"][:5], "vs", got["hops"][:5], "lengths", len(ref["hops"]), len(got["hops"]))
    sys.exit(1)
diffs = [abs(a - b) for a, b in zip(ref["scores"], got["scores"])]
print(f"{len(diffs)} scores, max |diff| {max(diffs):.6f}, ref max {max(ref['scores']):.4f}, got max {max(got['scores']):.4f}, "
      f"detections ref {ref['detections']} got {got['detections']}")
sys.exit(0 if max(diffs) < 0.02 and ref["detections"] == got["detections"] else 1)
