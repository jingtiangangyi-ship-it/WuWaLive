"""Map VMD morphs and eye bone rotations to the existing sparse WLF2 player."""
import math, struct, unicodedata

# Same order as WuWaLiveDetails.hpp and the managed host.
channels=(
    'M_Puff','M_Smile_L','M_Smile_R','M_OpenSmall','M_pout_Up','M_pout_Down','E_Close','E_Close_L',
    'E_Close_R','E_Smile_L','E_Smile_R','B_Happy','B_Sad','B_Anger','P_Nose_Up','P_Nose_Down',
    'P_M_jawLeft','P_M_jawRight','Pupil_Up','Pupil_Down','Pupil_L','Pupil_R','Pupil_Scale','M_Laugh',
    'A','Aa','B_AH_L','B_AH_R','B_Anger_L','B_Anger_R','B_Cheerful','B_Cheerful_L',
    'B_Cheerful_R','B_Down_Add','B_Down_Add_L','B_Down_Add_R','B_Flat','B_Flat_L','B_Flat_R','B_Happy_L',
    'B_Happy_R','B_Inside_Add','B_Puzzled_L','B_Puzzled_R','B_Sad_L','B_Sad_R','B_Up_Add','B_Up_Add_L',
    'B_Up_Add_R','C_Down_Face','C_M_Distant','C_Up_Face','C_ZL_Face','C_ZR_Face','E','E_Anger',
    'E_Anger_L','E_Anger_R','E_Blephar','E_Blephar_L','E_Blephar_R','E_Focus','E_Insipid','E_Sad',
    'E_Sad_L','E_Sad_R','E_Squint_L','E_Squint_R','E_Stare','E_Stare_L','E_Stare_R','I',
    'L_B','L_B_U','L_F','L_F_U','L_K_01','L_P','L_UP','L_Up',
    'L_Up_U','M_A','M_Anger','M_Close','M_Ennui_L','M_Ennui_R','M_Nutcracker','M_O',
    'M_Scared','M_ScaredTooth','M_Scared_Down_L','M_Scared_Down_R','M_Scared_Up_L','M_Scared_Up_R','M_Squint_L','M_Squint_R',
    'M_Trapezoid','M_meow_L','M_meow_R','O','P_M_Down_Add','P_M_Forward','P_M_LMove_Add','P_M_L_Add',
    'P_M_MidPoint_Add','P_M_MidPoint_Down','P_M_MidPoint_Up','P_M_RMove_Add','P_M_R_Add','P_M_Scale_Add','P_M_Stretch_L','P_M_Stretch_R',
    'P_M_UpDownView_Add','P_M_Up_Add','P_M_ZL_Add','P_M_ZR_Add','Pupil_Down_L','Pupil_Down_R','Pupil_In_L','Pupil_In_R',
    'Pupil_Out_L','Pupil_Out_R','Pupil_Up_L','Pupil_Up_R','R_B','R_B_U','R_F','R_F_U',
    'R_K_01','R_P','R_Up','R_Up_U','S_01','S_02','S_03','S_04',
    'S_05','S_06','S_07','S_08','S_09','S_10','S_11','S_12',
    'S_13','S_14','S_14_0','S_15','S_16','S_17','S_18','S_19',
    'S_20','S_21','S_22','S_23','S_24','S_25','S_26','S_27',
    'S_28','S_29','S_30','S_31','S_32','S_33','S_34','S_35',
    'S_36','S_37','S_38','S_39','S_40','S_41','S_42','S_43',
    'S_44','S_45','U','UTooth',
)

# Universal MMD / VRM / ARKit / CN / EN morph key -> list of (canonical_name, weight)
# No song-specific or character-specific entries.
MORPH_MAP: dict[str, list[tuple[str, float]]] = {
    # --- Eyes: Blink & Wink (symmetric blink writes E_Close + L/R; host skips E_Close when L/R exist) ---
    "まばたき": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "瞬き": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "閉じ目": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "眨眼": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "闭眼": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "blink": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "eyeblink": [("E_Close", 1.0), ("E_Close_L", 1.0), ("E_Close_R", 1.0)],
    "ウィンク": [("E_Close_L", 1.0)],
    "ウィンク2": [("E_Close_L", 1.0)],
    "ウィンク左": [("E_Close_L", 1.0)],
    "ウインク": [("E_Close_L", 1.0)],
    "ウインク2": [("E_Close_L", 1.0)],
    "左眨眼": [("E_Close_L", 1.0)],
    "wink": [("E_Close_L", 1.0)],
    "winkl": [("E_Close_L", 1.0)],
    "winkleft": [("E_Close_L", 1.0)],
    "eyeblinkleft": [("E_Close_L", 1.0)],
    "ウィンク右": [("E_Close_R", 1.0)],
    "ウィンク2右": [("E_Close_R", 1.0)],
    "ウインク右": [("E_Close_R", 1.0)],
    "ウインク2右": [("E_Close_R", 1.0)],
    "右眨眼": [("E_Close_R", 1.0)],
    "winkr": [("E_Close_R", 1.0)],
    "winkright": [("E_Close_R", 1.0)],
    "eyeblinkright": [("E_Close_R", 1.0)],

    # --- Eyes: Expressions (crescent smile strictly for genuine eye-smile keys!) ---
    "笑い": [("E_Smile_L", 1.0), ("E_Smile_R", 1.0)],
    "笑い1": [("E_Smile_L", 1.0), ("E_Smile_R", 1.0)],
    "にこり": [("E_Smile_L", 0.9), ("E_Smile_R", 0.9)],
    "笑眼": [("E_Smile_L", 1.0), ("E_Smile_R", 1.0)],
    "eyesmile": [("E_Smile_L", 1.0), ("E_Smile_R", 1.0)],
    "joy": [("E_Smile_L", 0.9), ("E_Smile_R", 0.9), ("B_Happy", 0.6)],
    "なごみ": [("E_Blephar", 0.65), ("E_Smile_L", 0.35), ("E_Smile_R", 0.35)],
    "じと目": [("E_Insipid", 1.0), ("E_Squint_L", 0.55), ("E_Squint_R", 0.55)],
    "じと目1": [("E_Insipid", 1.0), ("E_Squint_L", 0.55), ("E_Squint_R", 0.55)],
    "ジト目": [("E_Insipid", 1.0), ("E_Squint_L", 0.55), ("E_Squint_R", 0.55)],
    "半目": [("E_Blephar", 0.75)],
    "死んだ目": [("E_Insipid", 1.0)],
    "squint": [("E_Squint_L", 0.85), ("E_Squint_R", 0.85)],
    "eyesquintleft": [("E_Squint_L", 1.0)],
    "eyesquintright": [("E_Squint_R", 1.0)],
    "びっくり": [("E_Stare", 1.0), ("Pupil_Scale", 0.35), ("B_Up_Add", 0.5)],
    "びっくり1": [("E_Stare", 1.0), ("Pupil_Scale", 0.35), ("B_Up_Add", 0.5)],
    "びっくり2": [("E_Stare", 1.0), ("Pupil_Scale", 0.35), ("B_Up_Add", 0.5)],
    "びっくり3": [("E_Stare", 1.0), ("Pupil_Scale", 0.35), ("B_Up_Add", 0.5)],
    "見開き": [("E_Stare", 0.85)],
    "驚き": [("E_Stare", 0.95), ("B_Up_Add", 0.6), ("Pupil_Scale", 0.3)],
    "惊讶": [("E_Stare", 0.95), ("B_Up_Add", 0.6), ("Pupil_Scale", 0.3)],
    "surprise": [("E_Stare", 0.95), ("B_Up_Add", 0.6), ("Pupil_Scale", 0.3)],
    "eyewide": [("E_Stare", 0.85)],
    "eyewideleft": [("E_Stare_L", 1.0)],
    "eyewideright": [("E_Stare_R", 1.0)],
    "瞳小": [("Pupil_Scale", 0.85)],
    "缩瞳": [("Pupil_Scale", 0.85)],
    "恐ろしい子!": [("Pupil_Scale", 0.9), ("E_Stare", 0.85)],
    "はぅ": [("E_Sad", 0.5), ("B_Puzzled_L", 0.5), ("B_Puzzled_R", 0.5)],
    "はちゅ目": [("E_Stare", 0.65), ("Pupil_Scale", 0.5)],
    "キリッ": [("E_Focus", 0.75), ("B_Flat", 0.45)],
    "キリッ1": [("E_Focus", 0.75), ("B_Flat", 0.45)],
    "キリッ2": [("E_Focus", 0.75), ("B_Flat", 0.45)],
    "キリッ3": [("E_Focus", 0.75), ("B_Flat", 0.45)],
    "睨み": [("E_Focus", 0.85), ("E_Anger", 0.45)],
    "悲し目": [("E_Sad", 0.85)],
    "目怒り": [("E_Anger", 0.85)],

    # --- Eyes: Gaze / Pupil ---
    "上向き": [("Pupil_Up", 1.0)],
    "下向き": [("Pupil_Down", 1.0)],
    "左向き": [("Pupil_L", 1.0)],
    "右向き": [("Pupil_R", 1.0)],
    "寄り目": [("Pupil_In_L", 0.85), ("Pupil_In_R", 0.85)],
    "離れ目": [("Pupil_Out_L", 0.85), ("Pupil_Out_R", 0.85)],
    "eyelookupleft": [("Pupil_Up_L", 1.0)],
    "eyelookupright": [("Pupil_Up_R", 1.0)],
    "eyelookdownleft": [("Pupil_Down_L", 1.0)],
    "eyelookdownright": [("Pupil_Down_R", 1.0)],
    "eyelookinleft": [("Pupil_In_L", 1.0)],
    "eyelookinright": [("Pupil_In_R", 1.0)],
    "eyelookoutleft": [("Pupil_Out_L", 1.0)],
    "eyelookoutright": [("Pupil_Out_R", 1.0)],

    # --- Brows ---
    "上": [("B_Up_Add", 1.0)],
    "眉上": [("B_Up_Add", 1.0)],
    "抬眉": [("B_Up_Add", 1.0)],
    "browsup": [("B_Up_Add", 1.0)],
    "browinnerup": [("B_Up_Add", 0.85)],
    "browouterupleft": [("B_Up_Add_L", 1.0)],
    "browouterupright": [("B_Up_Add_R", 1.0)],
    "下": [("B_Down_Add", 1.0)],
    "眉下": [("B_Down_Add", 1.0)],
    "压眉": [("B_Down_Add", 1.0)],
    "browsdown": [("B_Down_Add", 1.0)],
    "browdownleft": [("B_Down_Add_L", 1.0)],
    "browdownright": [("B_Down_Add_R", 1.0)],
    "左眉上": [("B_Up_Add_L", 1.0)],
    "右眉上": [("B_Up_Add_R", 1.0)],
    "左眉下": [("B_Down_Add_L", 1.0)],
    "右眉下": [("B_Down_Add_R", 1.0)],
    "怒り": [("B_Anger", 1.0), ("E_Anger", 0.35)],
    "怒": [("B_Anger", 1.0), ("E_Anger", 0.35)],
    "生气": [("B_Anger", 1.0), ("E_Anger", 0.35)],
    "anger": [("B_Anger", 1.0), ("E_Anger", 0.35)],
    "angry": [("B_Anger", 1.0), ("E_Anger", 0.35)],
    "左怒り": [("B_Anger_L", 1.0)],
    "右怒り": [("B_Anger_R", 1.0)],
    "困る": [("B_Sad", 0.9), ("B_Puzzled_L", 0.35), ("B_Puzzled_R", 0.35)],
    "悲しい": [("B_Sad", 1.0), ("E_Sad", 0.35)],
    "悲": [("B_Sad", 1.0)],
    "困": [("B_Puzzled_L", 0.85), ("B_Puzzled_R", 0.85)],
    "难过": [("B_Sad", 1.0), ("E_Sad", 0.35)],
    "sad": [("B_Sad", 1.0), ("E_Sad", 0.35)],
    "sorrow": [("B_Sad", 1.0), ("E_Sad", 0.35)],
    "trouble": [("B_Sad", 0.85), ("B_Puzzled_L", 0.35), ("B_Puzzled_R", 0.35)],
    "左困る": [("B_Puzzled_L", 1.0)],
    "右困る": [("B_Puzzled_R", 1.0)],
    "真面目": [("B_Flat", 0.75), ("B_Down_Add", 0.3)],
    "认真": [("B_Flat", 0.75), ("B_Down_Add", 0.3)],
    "serious": [("B_Flat", 0.75), ("B_Down_Add", 0.3)],
    "にっこり": [("B_Happy", 0.8)],
    "喜": [("B_Happy", 0.8)],
    "happy": [("B_Happy", 0.8)],
    "cheer": [("B_Cheerful", 0.85)],
    "元気": [("B_Cheerful", 0.85)],
    "寄せ": [("B_Inside_Add", 1.0)],

    # --- Mouth: Vowels ---
    "あ": [("A", 1.0)],
    "あ2": [("Aa", 0.95), ("A", 0.45)],
    "あ3": [("A", 1.0)],
    "啊": [("A", 1.0)],
    "a": [("A", 1.0)],
    "aa": [("Aa", 1.0)],
    "い": [("I", 1.0)],
    "い1": [("I", 1.0)],
    "い2": [("I", 1.0)],
    "伊": [("I", 1.0)],
    "i": [("I", 1.0)],
    "う": [("U", 1.0)],
    "う1": [("U", 1.0)],
    "う2": [("U", 1.0)],
    "乌": [("U", 1.0)],
    "u": [("U", 1.0)],
    "え": [("E", 1.0)],
    "え1": [("E", 1.0)],
    "え2": [("E", 1.0)],
    "诶": [("E", 1.0)],
    "e": [("E", 1.0)],
    "お": [("O", 1.0)],
    "お1": [("O", 1.0)],
    "お2": [("O", 1.0)],
    "哦": [("O", 1.0)],
    "o": [("O", 1.0)],

    # --- Mouth: Expressions & Shapes (mouth corners NEVER drive closed eyes!) ---
    "口角上げ": [("M_Smile_L", 1.0), ("M_Smile_R", 1.0)],
    "口角上げ1": [("M_Smile_L", 1.0), ("M_Smile_R", 1.0)],
    "にやり": [("M_Smile_L", 0.9), ("M_Smile_R", 0.9)],
    "にやり2": [("M_Smile_L", 0.85), ("M_Smile_R", 0.85)],
    "にやり3": [("M_Smile_L", 0.85), ("M_Smile_R", 0.85)],
    "微笑": [("M_Smile_L", 0.85), ("M_Smile_R", 0.85)],
    "嘴角上扬": [("M_Smile_L", 1.0), ("M_Smile_R", 1.0)],
    "smile": [("M_Smile_L", 0.95), ("M_Smile_R", 0.95)],
    "mouthsmileleft": [("M_Smile_L", 1.0)],
    "mouthsmileright": [("M_Smile_R", 1.0)],
    "左口角上げ": [("M_Smile_L", 1.0)],
    "右口角上げ": [("M_Smile_R", 1.0)],
    "口角下げ": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ0": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ1": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ2": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ3": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ4": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ5": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ6": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ7": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ8": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "口角下げ9": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "への字": [("M_Ennui_L", 0.95), ("M_Ennui_R", 0.95)],
    "嘴角下垂": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "frown": [("M_Ennui_L", 1.0), ("M_Ennui_R", 1.0)],
    "mouthfrownleft": [("M_Ennui_L", 1.0)],
    "mouthfrownright": [("M_Ennui_R", 1.0)],
    "左口角下げ": [("M_Ennui_L", 1.0)],
    "右口角下げ": [("M_Ennui_R", 1.0)],
    "ワ": [("M_Laugh", 0.95)],
    "ワ1": [("M_Laugh", 0.95)],
    "大笑い": [("M_Laugh", 1.0)],
    "laugh": [("M_Laugh", 1.0)],
    "ω": [("M_meow_L", 1.0), ("M_meow_R", 1.0)],
    "猫口": [("M_meow_L", 1.0), ("M_meow_R", 1.0)],
    "ω□": [("M_meow_L", 0.8), ("M_meow_R", 0.8), ("M_OpenSmall", 0.55)],
    "倒ω": [("M_Ennui_L", 0.6), ("M_Ennui_R", 0.6), ("M_pout_Up", 0.4)],
    "ぷっくり": [("M_Puff", 1.0)],
    "膨らむ": [("M_Puff", 1.0)],
    "鼓嘴": [("M_Puff", 1.0)],
    "cheekpuff": [("M_Puff", 1.0)],
    "puff": [("M_Puff", 1.0)],
    "むっ": [("M_pout_Up", 0.9), ("M_pout_Down", 0.9)],
    "嘟嘴": [("M_pout_Up", 0.9), ("M_pout_Down", 0.9)],
    "pout": [("M_pout_Up", 0.9), ("M_pout_Down", 0.9)],
    "ん": [("M_Close", 0.85)],
    "口閉じ": [("M_Close", 1.0)],
    "mouthclose": [("M_Close", 1.0)],
    "口横広げ": [("P_M_Stretch_L", 1.0), ("P_M_Stretch_R", 1.0)],
    "mouthstretchleft": [("P_M_Stretch_L", 1.0)],
    "mouthstretchright": [("P_M_Stretch_R", 1.0)],
    "口上": [("P_M_Up_Add", 1.0)],
    "口下": [("P_M_Down_Add", 1.0)],
    "口前": [("P_M_Forward", 1.0)],
    "口左": [("P_M_LMove_Add", 1.0)],
    "口右": [("P_M_RMove_Add", 1.0)],
    "jawleft": [("P_M_jawLeft", 1.0)],
    "jawright": [("P_M_jawRight", 1.0)],
    "□": [("M_Trapezoid", 0.85)],
    "□1": [("M_Trapezoid", 0.85)],
    "□2": [("M_Trapezoid", 0.85)],
    "□3": [("M_Trapezoid", 0.85)],
    "口小": [("M_OpenSmall", 0.85)],
    "小開": [("M_OpenSmall", 0.85)],
    "びっくり口": [("M_Scared", 0.9)],
    "恐ろしい": [("M_Scared", 0.8)],
    "歯": [("UTooth", 1.0)],
    "舌": [("S_01", 0.85)],
    "ぺろっ": [("S_01", 0.85)],
    "てへぺろ": [("S_01", 0.85), ("E_Close_L", 0.85), ("M_Smile_L", 0.6), ("M_Smile_R", 0.6)],
    "tongueout": [("S_01", 0.85)],
    "鼻上げ": [("P_Nose_Up", 1.0)],
    "nosesneerleft": [("P_Nose_Up", 0.8)],
    "nosesneerright": [("P_Nose_Up", 0.8)],
    "鼻下げ": [("P_Nose_Down", 1.0)],
    "頬上": [("C_Up_Face", 1.0)],
    "頬下": [("C_Down_Face", 1.0)],
    "cheeksquintleft": [("C_ZL_Face", 0.85)],
    "cheeksquintright": [("C_ZR_Face", 0.85)],
}


indices={name:i for i,name in enumerate(channels)}
eye_names={name.encode('cp932'):slot for slot,names in enumerate((
    ('両目','両眼','eyes','Eyes'),('左目','左眼','eye_L','Eye_L'),('右目','右眼','eye_R','Eye_R'))) for name in names}
directions={k for k in channels if k.startswith('Pupil_') and k!='Pupil_Scale'}
vowels={'A','Aa','I','U','E','O','M_A','M_O','M_Close','M_OpenSmall'}

def targets(key):
    if key in indices:return [(key,1.)]
    return MORPH_MAP.get(key,MORPH_MAP.get(key.lower(),()))

def read(data):
    count=struct.unpack_from('<I',data,50)[0]
    pos=54+111*count
    total=struct.unpack_from('<I',data,pos)[0]
    if pos+4+23*total>len(data):raise ValueError('Truncated VMD morphs')
    tracks={}
    for i in range(total):
        raw,t,v=struct.unpack_from('<15sIf',data,pos+4+23*i)
        if not math.isfinite(v):raise ValueError('Nonfinite VMD morph')
        key=unicodedata.normalize('NFKC',raw.split(b'\0')[0].decode('cp932','replace'))
        if targets(key):tracks.setdefault(key,{})[2*t]=v
    eyes=[{}, {}, {}]
    for i in range(54,pos,111):
        slot=eye_names.get(data[i:i+15].split(b'\0')[0])
        if slot is None:continue
        frame,*q,curve=struct.unpack_from('<I12x4f64s',data,i+15)
        length=math.hypot(*q)
        if not math.isfinite(length) or length<1e-6:raise ValueError('Invalid eye rotation')
        eyes[slot][frame]=((0.,0.,0.,*(x/length for x in q)),curve)
    # Ignore the neutral frame-zero keys often saved for every bone and morph.
    return ({k:v for k,v in tracks.items() if max(v.values())>0},
            [d if any(abs(q[3])+abs(q[4])>1e-6 for q,_ in d.values()) else {} for d in eyes])

def kind(data):
    tracks,eyes=read(data)
    keys={k for key in tracks for k,_ in targets(key)}
    if not keys and not any(eyes):return None
    if keys<=directions:return 'G'
    if not any(eyes) and keys<=vowels:return 'L'
    return 'F'

def eye_motion(eyes,n):
    import numpy as np
    from adapter import mul,rot,stage,I
    from vmd import sample
    def curve(data):
        if not data:return I
        track=sorted(data),data
        return np.array([sample(track,f/2)[3:] for f in range(n)])
    common=curve(eyes[0])
    out={}
    def project(q,axes):
        f,r,u=stage(rot(q,np.array([0.,0.,-1.]))).T
        # Same signed right/up axes and 0.022 per degree as the interaction player.
        x=np.degrees(np.arctan2(r,f))*.022
        y=np.degrees(np.arctan2(u,np.hypot(f,r)))*.022
        scale=np.maximum(1.,np.hypot(x,y)/.65)
        for name,v in zip(axes,(-x,x,y,-y)):
            out['Pupil_'+name]=np.maximum(0.,v/scale)
    if eyes[1] or eyes[2]:
        for side,keys in enumerate([('Out_L','In_L','Up_L','Down_L'),('In_R','Out_R','Up_R','Down_R')]):
            q=mul(common,curve(eyes[side+1]))
            project(np.broadcast_to(q,(n,4)),keys)
    else:project(common,('L','R','Up','Down'))
    return out

def actor_tracks(paths,n):
    import numpy as np
    grid=np.arange(n)
    out={}
    for path in paths:
        if not path:continue
        tracks,eyes=read(path.read_bytes())
        layer={}
        for key,values in tracks.items():
            xs,ys=zip(*sorted(values.items()))
            curve=np.clip(np.interp(grid,xs,ys,left=0.),0,1).astype('f')
            if not curve.any():continue
            for name,weight in targets(key):
                layer[name]=np.maximum(layer.get(name,0.),curve*weight)
        if any(eyes):
            layer.update(eye_motion(eyes,n))
        if directions.intersection(layer):
            for key in directions:out.pop(key,None)
        out.update(layer)
    if 'E_Close_L' in out and 'E_Close_R' in out:
        out['E_Close']=np.maximum(out.get('E_Close',0.),np.minimum(out['E_Close_L'],out['E_Close_R']))
    return out

def export(folder,actors,output,n,overrides=()):
    import numpy as np
    tracks=[actor_tracks([folder/actor,*overrides[i::2]],n) for i,actor in enumerate(actors)]
    ids=sorted({indices[k] for tr in tracks for k,v in tr.items() if np.max(v)*255>.5})
    sparse=np.zeros((n,2,len(ids)),'u1')
    for side,tr in enumerate(tracks):
        for j,cid in enumerate(ids):
            if channels[cid] in tr:
                sparse[:,side,j]=np.rint(np.clip(tr[channels[cid]],0,1)*255)
    with (output/'face.bin').open('wb') as file:
        file.write(struct.pack('<4sii',b'WLF2',n,len(ids)))
        np.asarray(ids,'<u2').tofile(file)
        sparse.tofile(file)
