from PIL import Image
import os
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent
TRAIN_DIR = PROJECT_ROOT / 'dataset' / 'train'
TEST_DIR = PROJECT_ROOT / 'dataset' / 'test'

dirs = ['freshapples', 'freshbanana', 'freshoranges', 'rottenapples', 'rottenbanana', 'rottenoranges']

for dir in dirs:
    folder = TEST_DIR / dir
    
    for file_name in os.listdir(folder):
        source = folder / file_name
        im = Image.open(source)
        im = im.resize((200,200))
        im.save(fp=source)
