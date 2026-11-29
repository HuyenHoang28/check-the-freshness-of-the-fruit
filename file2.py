import os
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parent
file_name = PROJECT_ROOT / 'Data2.csv'

TRAIN_DIR = PROJECT_ROOT / 'dataset' / 'train'
dirs = ['freshapples', 'freshbanana', 'freshoranges', 'rottenapples', 'rottenbanana', 'rottenoranges']

fw = open(file_name, 'w')

fw.write('FOOD')
fw.write(',')
fw.write('QUALITY')
fw.write('\n')
count = 1
for dir in dirs:
    folder = TRAIN_DIR / dir
    for filename in os.listdir(folder):
        fw.write('food'+str(count))
        fw.write(',')
        if filename[0] == 'f':
            fw.write('1')
        else:
            fw.write('0')
        fw.write('\n')
        count += 1

fw.close()
