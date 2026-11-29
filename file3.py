import numpy as np
from PIL import Image
import os
from pathlib import Path

train_images = []

PROJECT_ROOT = Path(__file__).resolve().parent
TRAIN_DIR = PROJECT_ROOT / 'dataset' / 'train'
dirs = ['freshapples', 'freshbanana', 'freshoranges', 'rottenapples', 'rottenbanana', 'rottenoranges']

fw = open(PROJECT_ROOT / 'Data_new.csv', 'w')
fw.write('FOOD')
fw.write(',')
fw.write('QUALITY')
fw.write('\n')

count = 1

for dir in dirs:
    folder = TRAIN_DIR / dir
    for filename in os.listdir(folder):
        image = Image.open(folder / filename)
        data = np.asarray(image)
        
        if data.shape == (200, 200, 3):
            fw.write('food'+str(count))
            fw.write(',')
            if filename[0] == 'f':
                fw.write('1')
            else:
                fw.write('0')
            fw.write('\n')
            data = data/255
            train_images.append(data)
            count += 1

fw.close()

train_images = np.array(train_images)
