/* calib_text.h -- the calibration's texts in the five languages of the launcher (en, pt-BR, es, ja, ko).
 * scripts/test_calib_text.py checks that every row keeps the same printf fields and that the font has every character. */
#ifndef METRO_CALIB_TEXT_H
#define METRO_CALIB_TEXT_H

#define CALIB_LANGS 5
#define CALIB_TEXTS(X) \
    X(LOADING, "Loading calibration stage...", "Carregando a fase de calibração...", "Cargando la fase de calibración...", "キャリブレーションを読み込み中...", "보정 스테이지 불러오는 중...") \
    X(RETURNING, "Returning...", "Voltando...", "Volviendo...", "戻っています...", "돌아가는 중...") \
    X(TITLE, "AUDIO / VIDEO CALIBRATION", "CALIBRAÇÃO DE ÁUDIO / VÍDEO", "CALIBRACIÓN DE AUDIO / VÍDEO", "音声・映像の調整", "오디오 / 비디오 보정") \
    X(FULL, "Start full calibration (Audio + Video + 4B Test)", "Calibração completa (áudio + vídeo + teste 4B)", "Calibración completa (audio + vídeo + prueba 4B)", "すべて調整（音声＋映像＋4Bテスト）", "전체 보정 (오디오 + 비디오 + 4B 테스트)") \
    X(AUDIO_ONLY, "Audio calibration only", "Só a calibração de áudio", "Solo la calibración de audio", "音声のみ調整", "오디오만 보정") \
    X(VIDEO_ONLY, "Video calibration only", "Só a calibração de vídeo", "Solo la calibración de vídeo", "映像のみ調整", "비디오만 보정") \
    X(TEST_CURRENT, "Test current offsets on 4B song", "Testar os ajustes atuais numa música 4B", "Probar los ajustes actuales en una canción 4B", "今の設定を4Bの曲で試す", "현재 설정을 4B 곡으로 테스트") \
    X(MANUAL, "Manual offset adjustment", "Ajuste manual", "Ajuste manual", "手動で調整", "수동 조정") \
    X(RESET, "Reset offsets to 0 ms", "Zerar os ajustes (0 ms)", "Poner los ajustes a 0 ms", "0 ms に戻す", "0 ms로 초기화") \
    X(EXIT, "Exit", "Sair", "Salir", "終了", "나가기") \
    X(CURRENT, "Current:  Audio %+d ms   |   Video %+d ms", "Atual:  Áudio %+d ms   |   Vídeo %+d ms", "Actual:  Audio %+d ms   |   Vídeo %+d ms", "現在:  音声 %+d ms   |   映像 %+d ms", "현재:  오디오 %+d ms   |   비디오 %+d ms") \
    X(MOVE, "Move", "Mover", "Mover", "移動", "이동") \
    X(SELECT, "Select", "Escolher", "Elegir", "決定", "선택") \
    X(BACK, "Back", "Voltar", "Atrás", "戻る", "뒤로") \
    X(STEP_AUDIO, "STEP 1: AUDIO LATENCY", "PASSO 1: ATRASO DO ÁUDIO", "PASO 1: LATENCIA DE AUDIO", "ステップ1: 音声の遅延", "1단계: 오디오 지연") \
    X(TAP_SPACE, "Listen closely and tap Space on the beat.", "Ouça com atenção e bata Espaço no ritmo.", "Escucha con atención y pulsa Espacio al ritmo.", "よく聞いて、拍に合わせて Space を押してください。", "잘 듣고 박자에 맞춰 Space를 누르세요.") \
    X(TAP, "Listen closely and tap on the beat.", "Ouça com atenção e toque no ritmo.", "Escucha con atención y pulsa al ritmo.", "よく聞いて、拍に合わせて押してください。", "잘 듣고 박자에 맞춰 누르세요.") \
    X(COUNT_IN, "Count-in: %d / 4", "Contagem: %d / 4", "Cuenta atrás: %d / 4", "カウント: %d / 4", "카운트: %d / 4") \
    X(MEASURED, "Measured taps: %d / %d", "Batidas medidas: %d / %d", "Pulsaciones medidas: %d / %d", "計測した回数: %d / %d", "측정한 입력: %d / %d") \
    X(LAST_TAP, "Last tap: %+d ms", "Última batida: %+d ms", "Última pulsación: %+d ms", "直前の入力: %+d ms", "마지막 입력: %+d ms") \
    X(NO_VISUALS, "No moving visuals here so only your ears guide the beat.", "Nada se mexe aqui: só o ouvido guia o ritmo.", "Aquí nada se mueve: solo el oído marca el ritmo.", "画面は動きません。耳だけで拍を取ってください。", "화면은 움직이지 않습니다. 귀로만 박자를 맞추세요.") \
    X(FINISH, "Finish early", "Terminar antes", "Terminar antes", "途中で終了", "일찍 끝내기") \
    X(CANCEL, "Cancel", "Cancelar", "Cancelar", "中止", "취소") \
    X(STEP_VIDEO, "STEP 2: VIDEO", "PASSO 2: VÍDEO", "PASO 2: VÍDEO", "ステップ2: 映像", "2단계: 비디오") \
    X(MUTED, "(MUTED)", "(SEM SOM)", "(SIN SONIDO)", "（消音）", "(음소거)") \
    X(TAPS, "Taps: %d / %d", "Batidas: %d / %d", "Pulsos: %d / %d", "入力: %d / %d", "입력: %d / %d") \
    X(LAST, "Last: %+d ms", "Última: %+d ms", "Último: %+d ms", "直前: %+d ms", "직전: %+d ms") \
    X(TAP_LINE, "Tap on the line", "Bata na linha", "Pulsa en la línea", "線に合わせて押す", "선에 맞춰 누르기") \
    X(TEST_TITLE, "4B CALIB TEST", "TESTE 4B", "PRUEBA 4B", "4Bテスト", "4B 테스트") \
    X(EARLY_LATE, "EARLY  |  LATE", "CEDO  |  TARDE", "PRONTO  |  TARDE", "早い  |  遅い", "빠름  |  느림") \
    X(RESULT, "CALIBRATION RESULT", "RESULTADO DA CALIBRAÇÃO", "RESULTADO DE LA CALIBRACIÓN", "調整結果", "보정 결과") \
    X(TEST_STATS, "4B Test: %d hits (%d MAX100%%, %d BREAK) | Avg %+d ms", "Teste 4B: %d notas (%d MAX100%%, %d BREAK) | Média %+d ms", "Prueba 4B: %d notas (%d MAX100%%, %d BREAK) | Media %+d ms", "4Bテスト: %d打（MAX100%% %d、BREAK %d）| 平均 %+d ms", "4B 테스트: %d타 (MAX100%% %d, BREAK %d) | 평균 %+d ms") \
    X(SPREAD, "Spread  Audio: %s%d ms   Video: %s%d ms", "Variação  Áudio: %s%d ms   Vídeo: %s%d ms", "Variación  Audio: %s%d ms   Vídeo: %s%d ms", "ばらつき  音声: %s%d ms   映像: %s%d ms", "편차  오디오: %s%d ms   비디오: %s%d ms") \
    X(ROW_AUDIO, "Audio offset (notes & Judge vs BGM)", "Ajuste de áudio (notas e Judge x música)", "Ajuste de audio (notas y Judge / música)", "音声の補正（ノーツと判定／BGM）", "오디오 보정 (노트·판정 / BGM)") \
    X(ROW_VIDEO, "Video offset (visual note position)", "Ajuste de vídeo (posição das notas)", "Ajuste de vídeo (posición de las notas)", "映像の補正（ノーツの表示位置）", "비디오 보정 (노트 표시 위치)") \
    X(TEST_SONG, "Test on 4B song", "Testar numa música 4B", "Probar en una canción 4B", "4Bの曲で試す", "4B 곡으로 테스트") \
    X(REDO, "Redo calibration", "Calibrar de novo", "Repetir la calibración", "もう一度調整", "다시 보정") \
    X(SAVE, "Save & apply", "Salvar e aplicar", "Guardar y aplicar", "保存して適用", "저장하고 적용") \
    X(DISCARD, "Cancel (discard changes)", "Cancelar (descartar)", "Cancelar (descartar)", "キャンセル（変更を破棄）", "취소 (변경 버리기)") \
    X(ARROWS, "Arrows", "Setas", "Flechas", "矢印", "방향키")

#define CALIB_ID(id, en, pt, es, ja, ko) CT_##id,
enum { CALIB_TEXTS(CALIB_ID) CT_COUNT };
#define CALIB_ROW(id, en, pt, es, ja, ko) { en, pt, es, ja, ko },
static const char *const k_calib_text[CT_COUNT][CALIB_LANGS] = { CALIB_TEXTS(CALIB_ROW) };

#endif
