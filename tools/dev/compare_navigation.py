#!/usr/bin/env python3
"""Make before/after word, sentence and fast navigation comparisons for two Clarus builds.

    python3 tools/dev/compare_navigation.py before after --out listening
    python3 tools/dev/compare_navigation.py before after --out listening --language zh-TW

Supply installation prefixes containing tools/clarus-stage. The two versions
play at their original levels. See index.tsv for the text and exact positions.
"""

import argparse
import csv
from pathlib import Path
import subprocess
import tempfile
import wave

from compare_english import frames
from compare_stages import ENCODINGS, language_code


# A word in isolation, a quoted greeting and a network status announcement.
PROMPTS = {
    "en-GB": ("fire", "Good morning, said the old man.", "No network connection."),
    "de-DE": ("Löschen", "Guten Morgen, sagte der alte Mann.", "Keine Netzwerkverbindung."),
    "es-ES": ("respuesta", "Buenos días, dijo el anciano.", "Sin conexión a la red."),
    "es-MX": ("respuesta", "Buenos días, dijo el anciano.", "Sin conexión a la red."),
    "fr-FR": ("quatre", "Bonjour, dit le vieil homme.", "Aucune connexion au réseau."),
    "fr-CA": ("vous", "Bonjour, dit le vieil homme.", "Aucune connexion au réseau."),
    "it-IT": ("password", "Buongiorno, disse il vecchio.", "Nessuna connessione di rete."),
    "pt-BR": ("próximo", "Bom dia, disse o velho.", "Sem conexão de rede."),
    "fi-FI": ("hakutulokset", "Hyvää huomenta, sanoi vanha mies.", "Ei verkkoyhteyttä."),
    "ja-JP": ("そう", "おはよう、とおじいさんは言いました。", "ネットワークに接続できません。"),
    "ko-KR": ("설정", "안녕하세요, 할아버지가 말했습니다.", "네트워크에 연결할 수 없습니다."),
    "zh-CN": ("你", "早上好，老人说。", "没有网络连接。"),
    "zh-TW": ("我", "早上好，老人說。", "沒有網路連線。"),
    "pl-PL": ("wiadomość", "Dzień dobry, powiedział starszy pan.", "Brak połączenia z siecią."),
    "en-US": ("fire", "Good morning, said the old man.", "No network connection."),
}


def synth(prefix, tmp, lang, text, speed):
    raw = text.encode(ENCODINGS.get(lang, "cp1252"))
    escaped = "".join(f"\\x{b:02x}" for b in raw)
    session = tmp / "prompt.cls"
    session.write_text(f"lang {lang}\nvparam speed {speed}\ntext {escaped}\nthen\n", encoding="ascii")
    wav = tmp / "prompt.wav"
    subprocess.run([prefix / "tools/clarus-stage", "--session", session, "-w", wav],
                   check=True, stdout=subprocess.DEVNULL)
    return frames(wav)


def compare(args, tag, tmp, index):
    word, greeting, message = PROMPTS[tag]
    lang = language_code(tag)
    normal = 0
    with wave.open(str(args.out / f"{tag}.wav"), "wb") as stream:
        stream.setparams((1, 2, 11025, 0, "NONE", "not compressed"))
        for text, speed in ((word, 50), (greeting, 50), (message, 50), (message, 110)):
            old, new = (synth(p, tmp, lang, text, speed) for p in (args.before, args.after))
            first = stream.tell()
            stream.writeframesraw(old + bytes(2 * 4410))
            second = stream.tell()
            stream.writeframesraw(new + bytes(2 * 11025))
            index.writerow([tag, speed, text, first, second, len(old) // 2, len(new) // 2])
            if text == message:
                if speed == 50:
                    normal = len(new)
                elif len(new) >= normal:
                    raise ValueError(f"{tag} navigation did not speed up")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--language", choices=PROMPTS, action="append")
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    with (args.out / "index.tsv").open("w", newline="", encoding="utf-8") as file:
        index = csv.writer(file, delimiter="\t", lineterminator="\n")
        index.writerow(["language", "speed", "text", "before_start", "after_start", "before_samples", "after_samples"])
        for tag in args.language or PROMPTS:
            with tempfile.TemporaryDirectory() as tmp:
                compare(args, tag, Path(tmp), index)
            print(f"{tag} pairs saved")


if __name__ == "__main__":
    main()
