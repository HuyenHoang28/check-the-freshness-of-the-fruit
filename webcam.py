"""Run real-time fruit freshness classification from a webcam.

Press Q or Esc to exit. Put one apple, banana, or orange inside the centre box.
"""

from __future__ import annotations

import argparse
from collections import Counter, deque
from pathlib import Path

import cv2
import numpy as np

from predict import (
    DEFAULT_LABELS_PATH,
    DEFAULT_MODEL_PATH,
    freshness_status,
    fruit_name,
    load_model_and_labels,
)


def crop_centre_square(frame: np.ndarray) -> tuple[np.ndarray, tuple[int, int, int, int]]:
    """Return a square crop in the centre of a BGR camera frame and its coordinates."""
    height, width = frame.shape[:2]
    side = int(min(height, width) * 0.60)
    left = (width - side) // 2
    top = (height - side) // 2
    return frame[top : top + side, left : left + side], (left, top, left + side, top + side)


def predict_frame(model, class_names: list[str], crop: np.ndarray) -> tuple[str, float]:
    rgb = cv2.cvtColor(crop, cv2.COLOR_BGR2RGB)
    resized = cv2.resize(rgb, (224, 224), interpolation=cv2.INTER_AREA).astype("float32")
    probabilities = model.predict(np.expand_dims(resized, axis=0), verbose=0)[0]
    index = int(np.argmax(probabilities))
    return class_names[index], float(probabilities[index])


def draw_text(frame: np.ndarray, text: str, position: tuple[int, int], color: tuple[int, int, int]) -> None:
    cv2.putText(frame, text, position, cv2.FONT_HERSHEY_SIMPLEX, 0.75, (0, 0, 0), 4, cv2.LINE_AA)
    cv2.putText(frame, text, position, cv2.FONT_HERSHEY_SIMPLEX, 0.75, color, 2, cv2.LINE_AA)


def main() -> None:
    parser = argparse.ArgumentParser(description="Classify fruit freshness through a webcam.")
    parser.add_argument("--camera", type=int, default=0, help="Camera index, normally 0.")
    parser.add_argument("--model", type=Path, default=DEFAULT_MODEL_PATH)
    parser.add_argument("--labels", type=Path, default=DEFAULT_LABELS_PATH)
    parser.add_argument("--threshold", type=float, default=0.65, help="Minimum confidence to accept a prediction.")
    parser.add_argument("--window", type=int, default=7, help="Number of recent predictions to retain.")
    parser.add_argument("--required", type=int, default=5, help="Matching predictions required for a stable result.")
    args = parser.parse_args()

    if args.required > args.window or args.required < 1:
        parser.error("--required must be between 1 and --window")

    model, class_names = load_model_and_labels(args.model, args.labels)
    capture = cv2.VideoCapture(args.camera, cv2.CAP_DSHOW)
    if not capture.isOpened():
        capture = cv2.VideoCapture(args.camera)
    if not capture.isOpened():
        raise RuntimeError(f"Cannot open camera {args.camera}. Try --camera 1 if another camera is connected.")

    predictions: deque[tuple[str, float]] = deque(maxlen=args.window)
    window_name = "Fruit Freshness Detection — Q / Esc to quit"
    print("Camera opened. Press Q or Esc to quit.")

    try:
        while True:
            ok, frame = capture.read()
            if not ok:
                raise RuntimeError("Could not read a frame from the camera.")

            crop, (left, top, right, bottom) = crop_centre_square(frame)
            class_name, confidence = predict_frame(model, class_names, crop)
            if confidence >= args.threshold:
                predictions.append((class_name, confidence))

            counts = Counter(label for label, _ in predictions)
            label, occurrences = counts.most_common(1)[0] if counts else (None, 0)
            stable = label is not None and occurrences >= args.required

            box_color = (0, 190, 0) if stable and freshness_status(label) == "FRESH" else (0, 60, 230)
            if not stable:
                box_color = (0, 215, 255)
            cv2.rectangle(frame, (left, top), (right, bottom), box_color, 3)

            if stable:
                matching_confidences = [value for predicted, value in predictions if predicted == label]
                average_confidence = sum(matching_confidences) / len(matching_confidences)
                draw_text(frame, f"{fruit_name(label)} — {freshness_status(label)}", (20, 36), box_color)
                draw_text(frame, f"Confidence: {average_confidence:.1%}", (20, 70), box_color)
            else:
                draw_text(frame, "Analysing: keep one fruit inside the box", (20, 36), box_color)
                draw_text(frame, f"Current: {fruit_name(class_name)} ({confidence:.1%})", (20, 70), box_color)

            draw_text(frame, "Q / Esc: quit", (20, frame.shape[0] - 20), (230, 230, 230))
            cv2.imshow(window_name, frame)
            key = cv2.waitKey(1) & 0xFF
            if key in (ord("q"), 27):
                break
    finally:
        capture.release()
        cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
