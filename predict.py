"""Predict the freshness class of one fruit image.

Example:
    python predict.py t8.png
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np
import tensorflow as tf


PROJECT_ROOT = Path(__file__).resolve().parent
DEFAULT_MODEL_PATH = PROJECT_ROOT / "results" / "best_freshness_model.keras"
DEFAULT_LABELS_PATH = PROJECT_ROOT / "results" / "class_names.json"


def freshness_status(class_name: str) -> str:
    """Convert a six-class label into a user-facing freshness status."""
    if class_name.startswith("fresh"):
        return "FRESH"
    if class_name.startswith("rotten"):
        return "ROTTEN"
    return "UNKNOWN"


def fruit_name(class_name: str) -> str:
    name = class_name.removeprefix("fresh").removeprefix("rotten")
    return name.removesuffix("s").title()


def load_model_and_labels(model_path: Path, labels_path: Path):
    if not model_path.is_file():
        raise FileNotFoundError(f"Model file not found: {model_path}")
    if not labels_path.is_file():
        raise FileNotFoundError(f"Class-label file not found: {labels_path}")

    with labels_path.open(encoding="utf-8") as file:
        class_names = json.load(file)
    model = tf.keras.models.load_model(model_path, compile=False)
    return model, class_names


def predict_image(model, class_names: list[str], image_path: Path):
    if not image_path.is_file():
        raise FileNotFoundError(f"Image file not found: {image_path}")

    image = tf.keras.utils.load_img(image_path, target_size=(224, 224), color_mode="rgb")
    image_array = tf.keras.utils.img_to_array(image).astype("float32")
    probabilities = model.predict(np.expand_dims(image_array, axis=0), verbose=0)[0]
    index = int(np.argmax(probabilities))
    return class_names[index], float(probabilities[index]), probabilities


def main() -> None:
    parser = argparse.ArgumentParser(description="Classify one fruit image as fresh or rotten.")
    parser.add_argument("image", type=Path, help="Path to the image to classify.")
    parser.add_argument("--model", type=Path, default=DEFAULT_MODEL_PATH)
    parser.add_argument("--labels", type=Path, default=DEFAULT_LABELS_PATH)
    args = parser.parse_args()

    model, class_names = load_model_and_labels(args.model, args.labels)
    class_name, confidence, probabilities = predict_image(model, class_names, args.image)

    print(f"Fruit:      {fruit_name(class_name)}")
    print(f"Class:      {class_name}")
    print(f"Status:     {freshness_status(class_name)}")
    print(f"Confidence: {confidence:.1%}")
    print("\nAll class probabilities:")
    for label, probability in sorted(zip(class_names, probabilities), key=lambda item: item[1], reverse=True):
        print(f"  {label:16} {float(probability):.1%}")


if __name__ == "__main__":
    main()
