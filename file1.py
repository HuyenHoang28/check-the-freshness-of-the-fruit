import os
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent
TRAIN_DIR = PROJECT_ROOT / 'dataset' / 'train'
TEST_DIR = PROJECT_ROOT / 'dataset' / 'test'

dirs = ['freshapples', 'freshbanana', 'freshoranges', 'rottenapples', 'rottenbanana', 'rottenoranges']

for dir in dirs:
    count = 1
    folder = TEST_DIR / dir
    
    for file_name in os.listdir(folder):
        source = folder / file_name

        destination = folder / (dir + str(count) + ".png")

        if not os.path.isfile(destination):
            os.rename(source, destination)
        count += 1
