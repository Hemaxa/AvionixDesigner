#!/usr/bin/env python3
"""Побайтовое сравнение BIN редактора с All_together.py без подключения UART.

Загружаются только выбранные определения протокола и XML-загрузчика.
Главный цикл, pyserial, keyboard, numpy и OpenCV не исполняются.
"""
import argparse
import ast
import __future__
import json
import logging
import math
import os
from pathlib import Path
import random
import re
import subprocess
import xml.etree.ElementTree as ET

TEST_DIR = Path(__file__).resolve().parent
ROOT = TEST_DIR.parent.parent


def oracle(path):
    functions = {
        'fletcher32', '_be', 'build_packet', '_memory_payload', 'pack_modification',
        'pack_modification_static', 'pack_parameters', 'pack_layer3d', 'course_to_raw',
        'meters_to_height_raw', 'move_by_speed', 'setup_all', '_clean', 'to_signed',
    }
    classes = {'VbXML', 'VbDataWorks', 'VbDataLoader'}
    constants = {
        'MAGIC', 'FCS_SIZE', 'MSG_MODIFY_ROT', 'MSG_PARAMS', 'MSG_MODIFY_STATIC',
        'MSG_LAYER3D', 'OBJECT_TEMPLATES', '_SIGNED_FIELDS', '_COLOR_FIELDS',
        '_SIMPLE_TYPES', 'STATIC_CHUNK_SIZE', 'COURSE_MODULUS', 'COURSE_SCALE',
        'HEIGHT_SCALE', 'HEIGHT_RAW_MIN', 'HEIGHT_RAW_MAX', 'COORD_MASK',
        'COURSE_MASK', 'HEIGHT_MASK', 'METERS_PER_POINT', 'SUBUNITS_PER_POINT',
    }
    selected = []
    for node in ast.parse(path.read_text(encoding='utf-8')).body:
        if isinstance(node, ast.FunctionDef) and node.name in functions:
            selected.append(node)
        elif isinstance(node, ast.ClassDef) and node.name in classes:
            selected.append(node)
        elif isinstance(node, ast.Assign):
            names = {n.id for t in node.targets for n in ast.walk(t) if isinstance(n, ast.Name)}
            if names and names <= constants:
                selected.append(node)
    namespace = {'ET': ET, 'logger': logging.getLogger('reference'), 'math': math}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(path), 'exec',
                 flags=__future__.annotations.compiler_flag), namespace)
    return namespace


def frames(data):
    result, offset = [], 0
    while offset < len(data):
        if data[offset:offset + 4] != b'SAIN' or len(data) - offset < 11:
            raise AssertionError(f'Invalid packet at byte {offset}')
        length = int.from_bytes(data[offset + 4:offset + 6], 'big')
        packet = data[offset:offset + 6 + length]
        if length < 5 or len(packet) != 6 + length:
            raise AssertionError(f'Truncated packet at byte {offset}')
        result.append(packet)
        offset += len(packet)
    return result


def word(fields, values):
    result = 0
    for name, offset, width in fields:
        result |= (values.get(name, 0) & ((1 << width) - 1)) << offset
    return f'{result:038X}'


def layer3d_payload(x, y, course, height, yscreen, enable=1, side=1):
    """Раскладка из «Схема параметров 3Д вид.jpg». All_together.py задаёт только кадр 0x06."""
    data = enable | (side << 1) | (x << 2) | (y << 21) | (course << 40)
    data |= (height & 0x1ffff) << 59
    data |= yscreen << 76
    return data.to_bytes(19, 'little')


def editor_settings(root):
    """Метаданные сцены ссылаются на неизменённые эталонные init/data."""
    editor = ET.SubElement(root, 'editor')
    workspace = ET.SubElement(editor, 'workspace', {
        'canvas-width': root.get('width'), 'canvas-height': root.get('height'),
        'background': '#ff000000', 'show-grid': 'false', 'grid-step': '10',
        'grid-color': '#3778b4c8', 'snap-to-canvas': 'true', 'snap-to-grid': 'false',
        'snap-to-objects': 'false', 'canvas-guide-color': '#d2ff5c7a',
        'grid-guide-color': '#d256d3ff', 'object-guide-color': '#dcffca58'})
    ET.SubElement(workspace, 'project-name').text = root.get('name')
    ET.SubElement(workspace, 'view', {'scale': '1', 'offset-x': '0', 'offset-y': '0',
                                    'proportional-resize': 'false', 'rotation-snapping': 'false'})
    layers = ET.SubElement(editor, 'layers', {'active-id': '1', 'show-all': 'false', 'next-id': '2'})
    layer = ET.SubElement(layers, 'layer', {'id': '1', 'selection-color': '#ff00c8f0'})
    ET.SubElement(layer, 'name').text = 'Layer 1'
    scene = ET.SubElement(editor, 'scene', order='front-to-back')
    ET.SubElement(editor, 'groups', {'next-id': '1'})
    ET.SubElement(editor, 'resources')
    hardware_objects = [obj for obj in root.find('objects') if obj.tag != 'font']
    for index, (hardware_index, hardware) in enumerate(reversed(list(enumerate(hardware_objects))), 1):
        tag = hardware.tag
        obj = ET.SubElement(scene, 'object', {'id': f'object-{index}', 'type': 'rectangle' if tag == 'rectangle_a' else tag,
                                            'export-tag': tag, 'layer-id': '1', 'hardware-index': str(hardware_index)})
        ET.SubElement(obj, 'name')
        flags = ET.SubElement(obj, 'flags', {'visible': 'true', 'selection-locked': 'false',
                              'export-enabled': 'true', 'resize-locked': 'false', 'imported-hardware': 'false'})
        ET.SubElement(flags, 'restriction-hint')


def fixture(path, ref, rotation=(32768, 56756)):
    root = ET.Element('project', name='UART reference', width='1024', height='768', bgcolor='#0')
    parameters, objects = ET.SubElement(root, 'parameters'), ET.SubElement(root, 'objects')
    fields = {
        'layer3d': [('enable',0,1),('side',1,1),('x',2,19),('y',21,19),('course',40,19),
                    ('height',59,17),('yscreen',76,10),('padding',86,66)],
    }
    for name in ['rectangle', 'rectangle_a', 'rotationobject', 'staticgroup']:
        fields[name] = [(k,v['offset'],v['size']) for k,v in ref['OBJECT_TEMPLATES'][name].items()]
        # Эталон называет поле alpha; схема редактора использует имя alph.
        fields[name] = [('alph' if k == 'alpha' else k, o, w) for k,o,w in fields[name]]
        end = max(o+w for _,o,w in fields[name]); fields[name].append(('padding',end,150-end))
    for name, schema in fields.items():
        tag = ET.SubElement(parameters, name)
        for field, offset, width in schema:
            ET.SubElement(tag, field, offset=str(offset), size=str(width))
    layer = ET.SubElement(objects, 'layer3d')
    pose = layer3d_payload(65, 131104, ref['course_to_raw'](45.05), ref['meters_to_height_raw'](8000.25), 1023)
    ET.SubElement(layer, 'init').text = f'{int.from_bytes(pose,"little"):038X}'
    for name, values in [
        ('rectangle',dict(enb=1,color=0x563412,colorb=0xabcdef,x0=15,y0=20,w=120,h=80,a=2)),
        ('rectangle_a',dict(enb=1,color=0x00ff88,colorb=0x112233,alph=3,x0=160,y0=35,w=100,h=60,a=1)),
        ('rotationobject',dict(enb=1,color=0xaabbcc,xrot=350,yrot=240,left=-5,top=-6,right=5,bottom=5,sq=2,sin=rotation[0],cos=rotation[1])),
        ('staticgroup',dict(enb=1,color=0xfedcba,x=400,y=300,w=32,h=32,addr=0)),
    ]:
        obj = ET.SubElement(objects, name)
        ET.SubElement(obj,'init').text = word(fields[name],values)
        if name == 'rotationobject':
            ET.SubElement(obj,'data',width='10',height='11').text = ', '.join(str((i*3+i//10)%8) for i in range(110))
        if name == 'staticgroup':
            obj.set('nomber','2')
            ET.SubElement(obj,'init',index='2').text = word(fields[name],{**values,'enb':0,'x':450,'addr':1024})
            ET.SubElement(obj,'data').text = ', '.join(str((i*5+i//32)%8) for i in range(2048))
    editor_settings(root)
    ET.indent(root)
    ET.ElementTree(root).write(path,encoding='utf-8',xml_declaration=True)
    return pose


class Capture:
    """Подменяет порт при проверке и собирает исходные байты без переупаковки."""
    def __init__(self): self.data = bytearray()
    def write(self, data): self.data.extend(data); return len(data)


def run_editor(app, option, source, output, expected_returncode=0):
    if not source.is_file():
        raise FileNotFoundError(f'Input XML does not exist: {source}')
    output.unlink(missing_ok=True)
    command = [str(app), option, str(source), str(output)]
    result = subprocess.run(command, capture_output=True, text=True,
                            encoding='utf-8', errors='replace',
                            env={**os.environ, 'QT_QPA_PLATFORM':'offscreen'})
    diagnostics = (f'Command: {command!r}\nExit code: {result.returncode}\n'
                   f'STDOUT:\n{result.stdout}\nSTDERR:\n{result.stderr}')
    log = output.with_suffix(output.suffix + '.log')
    log.write_text(diagnostics, encoding='utf-8')
    if result.returncode != expected_returncode:
        raise RuntimeError(f'Expected exit code {expected_returncode}. '
                           f'Diagnostics saved to {log}\n{diagnostics}')
    return result


def verify_rejected_xml(app, reference_xml, output_dir):
    """Создаем неправильные XML из свежего примера, без локальных tests/*.xml."""
    def check(name, root):
        source = output_dir/f'reject-{name}.xml'
        output = output_dir/f'reject-{name}.bin'
        ET.indent(root)
        ET.ElementTree(root).write(source, encoding='utf-8', xml_declaration=True)
        result = run_editor(app, '--export-bin', source, output, expected_returncode=1)
        if not result.stderr.strip() or output.exists():
            raise AssertionError(f'{name}: invalid XML must report an error without producing a BIN')
        print(f'{name}: unsupported XML rejected with an error')

    for canonical, alias in [('rotationobject', 'rotation_object'),
                             ('staticgroup', 'static_group'),
                             ('layer3d', 'three_d_view')]:
        root = ET.parse(reference_xml).getroot()
        root.find(f'parameters/{canonical}').tag = alias
        root.find(f'objects/{canonical}').tag = alias
        check(alias, root)

    root = ET.parse(reference_xml).getroot()
    root.find('parameters/layer3d/yscreen').tag = 'pitch'
    check('old-screen-field', root)

    root = ET.parse(reference_xml).getroot()
    root.find('parameters/layer3d/x').set('size', '17')
    check('old-coordinate-layout', root)

    for bit in (86, 117, 118, 149, 150, 151):
        root = ET.parse(reference_xml).getroot()
        init = root.find('objects/layer3d/init')
        init.text = f'{int(init.text, 16) | (1 << bit):038X}'
        check(f'layer3d-reserved-{bit}', root)


def generate_vectors(ref, output):
    rng = random.Random(20261027)
    vectors = []
    for i in range(1000):
        course = rng.uniform(-720,720)
        height = rng.uniform(-20000,20000)
        x,y,screen = rng.randrange(524288),rng.randrange(524288),rng.randrange(1024)
        raw_course,raw_height = ref['course_to_raw'](course),ref['meters_to_height_raw'](height)
        enable, side = i & 1, (i >> 1) & 1
        payload = layer3d_payload(x,y,raw_course,raw_height,screen,enable,side)
        vectors.append(dict(enable=enable,side=side,x=x,y=y,course=course,height=height,yscreen=screen,
                            course_raw=raw_course,height_raw=raw_height,payload=payload.hex(),
                            packet=ref['pack_layer3d'](payload).hex()))
    for value in [-2.5,-1.5,-0.5,0.5,1.5,2.5,100.5,524286.5]:
        course=value/ref['COURSE_SCALE'];height=value/4
        payload=layer3d_payload(0,0,ref['course_to_raw'](course),ref['meters_to_height_raw'](height),1023)
        vectors.append(dict(enable=1,side=1,x=0,y=0,course=course,height=height,yscreen=1023,
                            course_raw=ref['course_to_raw'](course),height_raw=ref['meters_to_height_raw'](height),
                            payload=payload.hex(),packet=ref['pack_layer3d'](payload).hex()))
    output.write_text(json.dumps(vectors,indent=2))


def generate_pitch_vectors(ref, output):
    """Независимые векторы по pack_pitch_scale/signed_q9_7 из pitch_scale_control_raw.py.

    Не импортируем Tk/pyserial и не требуем наличия пульта настройки в установленном приложении.
    """
    cases = [(1, 0, 960, 540, 0, 0), (1, 1, 960, 540, -10.5, -30),
             (0, 0, 0, 0, -90, -180), (1, 1, 4095, 4095, 90, 180)]
    for value in [-2.5, -1.5, -0.5, 0.5, 1.5, 2.5]:
        cases.append((1, 0, 960.5, 541.5, value / 128, value / 128))
    rng = random.Random(20261120)
    for _ in range(128):
        cases.append((rng.randrange(2), rng.randrange(2), rng.randrange(4096), rng.randrange(4096),
                      rng.uniform(-90, 90), rng.uniform(-180, 180)))
    vectors = []
    for i, (enable, mode, cx, cy, pitch, rotation) in enumerate(cases):
        word = (enable | (mode << 1) | (round(cx) << 2) | (round(cy) << 14)
                | ((round(pitch * 128) & 0xffff) << 26)
                | ((round(rotation * 128) & 0xffff) << 42))
        payload = word.to_bytes(19, 'big')
        param_id = i * 397 % 65536
        vectors.append(dict(enable=enable, mode=mode, cx=cx, cy=cy, pitch=pitch, rotation=rotation,
                            param_id=param_id, payload=payload.hex(),
                            packet=ref['pack_parameters'](param_id, payload).hex()))
    output.write_text(json.dumps(vectors, indent=2))


def generate_bank_vectors(ref, output):
    """Исполняем упаковщик из присланного Python, без Tk, UART и главного цикла."""
    path = ROOT / 'docs/Все, что есть по шкалам/scale_controler_new.py'
    names = {'signed_q7', 'hex_to_rgb24', 'pack_roll_scale', 'fletcher32', 'make_packet', 'make_raw_packet'}
    selected = [node for node in ast.parse(path.read_text(encoding='utf-8')).body
                if isinstance(node, ast.FunctionDef) and node.name in names]
    namespace = {'MAGIC': b'SAIN'}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(path), 'exec'), namespace)
    cases = [(1, 960, 540, 0, 78, '#D3D3D3', '#9C4868', 1),
             (0, 0, 0, -180, 0, '#000000', '#FFFFFF', 0),
             (1, 4095, 4095, 180, 4095, '#FFFFFF', '#000000', 1)]
    for value in [-2.5, -1.5, -0.5, 0.5, 1.5, 2.5]:
        cases.append((1, 960, 540, value / 128, 78, '#123456', '#ABCDEF', 1))
    rng = random.Random(20261125)
    for _ in range(128):
        cases.append((rng.randrange(2), rng.randrange(4096), rng.randrange(4096),
                      rng.uniform(-180, 180), rng.randrange(4096),
                      f'#{rng.randrange(1 << 24):06X}', f'#{rng.randrange(1 << 24):06X}', rng.randrange(2)))
    vectors = []
    for i, case in enumerate(cases):
        word = namespace['pack_roll_scale'](*case[:4], *case[5:])
        enable, cx, cy, bank, radius, tick, mark20, valid = case
        param_id = i * 397 % 65536
        vectors.append(dict(enable=enable, cx=cx, cy=cy, bank=bank, radius=0,
                            tick=tick, mark20=mark20, valid=valid, param_id=param_id,
                            payload=word.to_bytes(19, 'big').hex(),
                            packet=ref['pack_parameters'](param_id, word.to_bytes(19, 'big')).hex()))
    output.write_text(json.dumps(vectors, indent=2))


def generate_compass_vectors(ref, output):
    """Enable и параметры — pack_compass_tape; расширенный диапазон signed Q7 — 17 бит."""
    path = ROOT / 'docs/Все, что есть по шкалам/scale_controler_new.py'
    selected = [node for node in ast.parse(path.read_text(encoding='utf-8')).body
                if isinstance(node, ast.FunctionDef) and node.name in {'hex_to_rgb24', 'pack_compass_tape'}]
    namespace = {'DEFAULT_COMPASS_COLOR': '#FFFFFF'}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(path), 'exec'), namespace)
    cases = [(0, 0, 0), (4095, -512, 0xFFFFFF), (540, 511.9921875, 0x123456),
             (540, 256, 0xABCDEF), (540, 360, 0xD3D3D3), (540, -360, 0x010203),
             (540, 359.9921875, 0xFF0000)]
    for raw in [-2.5, -1.5, -0.5, 0.5, 1.5, 2.5]:
        cases.append((540.5, raw / 128, 0x123456))
    rng = random.Random(20261126)
    for _ in range(128):
        cases.append((rng.randrange(4096), rng.uniform(-512, 511.9921875), rng.randrange(1 << 24)))
    vectors = []
    for i, (y, course, color) in enumerate(cases):
        enabled = i % 2
        if -180 <= course <= 180:
            word = namespace['pack_compass_tape'](enabled, round(y), course, f'{color:06X}')
        else:
            word = enabled | (round(y) << 2) | ((round(course * 128) & 0x1FFFF) << 14) | (color << 31)
        payload = word.to_bytes(19, 'big')
        param_id = i * 397 % 65536
        vectors.append(dict(enabled=enabled, y=y, course=course, color=color, param_id=param_id,
                            payload=payload.hex(), packet=ref['pack_parameters'](param_id, payload).hex()))
    output.write_text(json.dumps(vectors, indent=2))


def generate_engine_vectors(ref, output):
    """Параметры из пульта; UART FCS — действующий протокол All_together.py.

    В scale_controler.py b += byte отличается от штатного Fletcher b += a.
    Это отличие пульта не переносится в протокол редактора.
    """
    path = ROOT / 'docs/Все, что есть по шкалам/scale_controler_new.py'
    names = {'pack_engine_scale', 'fletcher32', 'make_packet', 'make_raw_packet'}
    selected = [node for node in ast.parse(path.read_text(encoding='utf-8')).body
                if isinstance(node, ast.FunctionDef) and node.name in names]
    namespace = {'MAGIC': b'SAIN', 'math': __import__('math')}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(path), 'exec'), namespace)
    cases = [(1, 48, 110, 3, [True]*4, [31., 33., 30., 30.], 'ВЗЛ'),
             (0, 0, 4095, 1, [False]*4, [0., 100., 50., 30.], ''),
             (1, 4095, 0, 4, [True]*4, [0., 100., 50., 10.], 'МГ')]
    rng = random.Random(20261201)
    for _ in range(128):
        cases.append((rng.randrange(2), rng.randrange(4096), rng.randrange(4096), rng.randrange(1, 5),
                      [bool(rng.randrange(2)) for _ in range(4)], [rng.uniform(0, 100) for _ in range(4)],
                      rng.choice(['', 'НОМ', 'ВЗЛ', 'КР', 'НФМ', 'МГ'])))
    vectors = []
    for i, case in enumerate(cases):
        word = namespace['pack_engine_scale'](*case)
        enable, x, y, count, enabled, values, caption = case
        param_id = i * 397 % 65536
        vectors.append(dict(enable=enable, x=x, y=y, count=count, enabled=enabled, values=values,
                            caption=['', 'НОМ', 'ВЗЛ', 'КР', 'НФМ', 'МГ'].index(caption), param_id=param_id,
                            payload=word.to_bytes(19, 'big').hex(), packet=ref['pack_parameters'](param_id, word.to_bytes(19, 'big')).hex()))
    output.write_text(json.dumps(vectors, indent=2))


def generate_speed_vectors(ref, output):
    """Исполняем pack_speedscale актуального пульта; UART FCS — All_together.py."""
    path = ROOT / 'docs/Все, что есть по шкалам/scale_controler_new.py'
    selected = [node for node in ast.parse(path.read_text(encoding='utf-8')).body
                if isinstance(node, ast.FunctionDef) and node.name == 'pack_speedscale']
    namespace = {}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(path), 'exec'), namespace)
    defaults = dict(enable=1, x=591, y=140, cur=300, pred=300, alpha=255, v0=22.3,
                    k=116.4, adaptive=1, ext=1, trend=1, predv=1, is_mach=0, edit=0,
                    minw=0, maxw=0, air=0, src=0, lmode=0, lstate=0, flap=0,
                    tmach=.78, cmach=.78, gs=300,
                    tgt=320, vmin=220, vmax=600, v1=250, vr=270, v2=290, vt=310, fl=280)
    marks = ['tgt', 'vmin', 'vmax', 'v1', 'vr', 'v2', 'vt', 'fl']
    defaults.update({'st_' + k: 1 for k in marks})
    ranges = {k: (0, 1800) for k in ['cur', 'pred', 'gs'] + marks}
    ranges.update(x=(0, 1819), y=(0, 617), alpha=(0, 255), v0=(1/65536, 0xffffffff/65536),
                  k=(1/65536, 0xffffffff/65536), tmach=(0, 655.35), cmach=(0, 655.35))
    for k in ['enable', 'adaptive', 'ext', 'trend', 'predv', 'is_mach', 'edit', 'minw', 'maxw']:
        ranges[k] = (0, 1)
    ranges.update(air=(0, 3), src=(0, 2), lmode=(0, 2), lstate=(0, 3), flap=(0, 4))
    ranges.update({'st_' + k: (0, 3) for k in marks})
    cases = [defaults]
    for key, limits in ranges.items():
        for v in limits:
            cases.append(dict(defaults, **{key: v}))
    for key in ['cur', 'pred', 'gs'] + marks:
        for v in [.5/16, 1.5/16, 2.5/16]:
            cases.append(dict(defaults, **{key: v}))
    rng = random.Random(20261211)
    integers = {'x', 'y', 'alpha', 'enable', 'adaptive', 'ext', 'trend', 'predv', 'is_mach', 'edit',
                'minw', 'maxw', 'air', 'src', 'lmode', 'lstate', 'flap'} | {'st_' + k for k in marks}
    for _ in range(128):
        cases.append({k: rng.randint(int(lo), int(hi)) if k in integers else rng.uniform(lo, hi)
                      for k, (lo, hi) in ranges.items()})
    vectors = []
    for i, d in enumerate(cases):
        word = namespace['pack_speedscale'](d)
        words = [(word >> (150 * n)) & ((1 << 150) - 1) for n in range(3)]
        param_id = i * 251 % 65534
        vectors.append(dict(parameters=d, words=[f'{w:038x}' for w in words], param_id=param_id,
                            packets=[ref['pack_parameters'](param_id+n, w.to_bytes(19, 'big')).hex()
                                     for n, w in enumerate(words)]))
    output.write_text(json.dumps(vectors, indent=2))


def generate_pipeline_types(output):
    source = (ROOT / 'docs/Все, что есть по шкалам/tube_config_pkg.sv').read_text()
    enum = source.split('typedef enum int {', 1)[1].split('}', 1)[0]
    output.write_text(json.dumps(dict((name, int(value)) for name, value in
                                     re.findall(r'(TYPE_\w+)\s*=\s*(\d+)', enum)), indent=2))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app',type=Path,required=True)
    parser.add_argument('--reference',type=Path,default=TEST_DIR/'All_together.py')
    parser.add_argument('--output',type=Path,default=ROOT/'build/verification')
    args=parser.parse_args();args.output.mkdir(parents=True,exist_ok=True)
    ref=oracle(args.reference)
    cases = {'right': (32768, 56756), 'negative-sin': (-32768, 56756),
             'negative-cos': (32768, -56756), 'negative-both': (-32768, -56756)}
    for name, rotation in cases.items():
        xml=args.output/f'reference-{name}.xml'
        pose=fixture(xml,ref,rotation)
        capture=Capture();loader=ref['VbDataLoader'](capture,ref['VbXML'](str(xml)).get_dict())
        loader.load_objects();capture.write(ref['pack_layer3d'](pose))
        expected=bytes(capture.data[1:]) # Начальный 0x00 относится к UART-сеансу, а не BIN.
        expected_file=args.output/f'python-{name}.bin';expected_file.write_bytes(expected)
        actual_file=args.output/f'editor-{name}.bin'
        run_editor(args.app,'--export-bin',xml,actual_file);actual=actual_file.read_bytes()
        if actual!=expected:
            first=next((i for i,(a,b) in enumerate(zip(actual,expected)) if a!=b),min(len(actual),len(expected)))
            raise AssertionError(f'{name}: BIN differs at byte {first}, editor={len(actual)}, reference={len(expected)}')
        print(f'{name}: identical complete BIN, {len(actual)} bytes, {len(frames(actual))} packets')
    verify_rejected_xml(args.app, args.output/'reference-right.xml', args.output)
    generate_vectors(ref,args.output/'position-vectors.json')
    generate_pitch_vectors(ref,args.output/'pitch-vectors.json')
    generate_bank_vectors(ref, args.output/'bank-vectors.json')
    generate_compass_vectors(ref,args.output/'compass-vectors.json')
    generate_pipeline_types(args.output/'pipeline-types.json')
    generate_engine_vectors(ref, args.output/'engine-vectors.json')
    generate_speed_vectors(ref, args.output/'speed-vectors.json')
    print('Generated Python position vectors for AvionixProtocolTests.')


if __name__=='__main__': main()
