/* dialog_text.h -- the host dialogs' texts (game/dialog.c) in the five languages of the launcher (en, pt-BR, es, ja, ko).
 * The English text is the key: dialog.c draws it in the player's language, and leaves what has no row as it is.
 * scripts/test_calib_text.py checks fields, characters and that dialog.c's own lists all have a row. */
#ifndef METRO_DIALOG_TEXT_H
#define METRO_DIALOG_TEXT_H

#define DIALOG_TEXTS(X) \
    X("Game", "Jogo", "Juego", "ゲーム", "게임") \
    X("Controls", "Controles", "Controles", "操作", "조작") \
    X("Auto velocity", "Velocidade automática", "Velocidad automática", "オートベロシティ", "자동 속도") \
    X("Auto fever", "Fever automático", "Fever automático", "オートフィーバー", "자동 피버") \
    X("Score (1,000,000 points)", "Pontuação (1.000.000 pontos)", "Puntuación (1.000.000 puntos)", "スコア（100万点）", "점수 (100만 점)") \
    X("Judgment windows", "Janelas de julgamento", "Ventanas de juicio", "判定の幅", "판정 범위") \
    X("Unlock everything", "Desbloquear tudo", "Desbloquear todo", "すべて解放", "모두 해금") \
    X("Wrong key on a note", "Tecla errada na nota", "Tecla equivocada en la nota", "ノーツの押し間違い", "노트에서 다른 키") \
    X("Green notes", "Notas verdes", "Notas verdes", "緑ノーツ", "초록 노트") \
    X("Check for updates", "Procurar atualizações", "Buscar actualizaciones", "更新を確認", "업데이트 확인") \
    X("Button symbols", "Símbolos dos botões", "Símbolos de los botones", "ボタンの表示", "버튼 표시") \
    X("Confirm button", "Botão de confirmar", "Botón de confirmar", "決定ボタン", "확인 버튼") \
    X("Keyboard", "Teclado", "Teclado", "キーボード", "키보드") \
    X("Controller", "Controle", "Mando", "コントローラー", "컨트롤러") \
    X("Touch haptics", "Vibração ao toque", "Vibración táctil", "タッチ振動", "터치 진동") \
    X("Frame rate limit", "Limite de quadros", "Límite de fotogramas", "フレームレート上限", "프레임 제한") \
    X("Video upscaling", "Upscaling dos vídeos", "Reescalado de vídeo", "映像の高画質化", "영상 업스케일") \
    X("VRR (G-Sync/FreeSync)", "VRR (G-Sync/FreeSync)", "VRR (G-Sync/FreeSync)", "VRR (G-Sync/FreeSync)", "VRR (G-Sync/FreeSync)") \
    X("AI texture pack", "Pacote de texturas por IA", "Pack de texturas por IA", "AIテクスチャパック", "AI 텍스처 팩") \
    X("AI texture model", "Modelo de texturas por IA", "Modelo de texturas por IA", "AIテクスチャのモデル", "AI 텍스처 모델") \
    X("Texture filter", "Filtro de texturas", "Filtro de texturas", "テクスチャフィルター", "텍스처 필터") \
    X("Audio buffer", "Buffer de áudio", "Búfer de audio", "音声バッファ", "오디오 버퍼") \
    X("Keysounds", "Keysounds", "Keysounds", "キー音", "키음") \
    X("From the buttons", "Pelos botões", "Con los botones", "ボタンで", "버튼으로") \
    X("With the music", "Junto com a música", "Junto con la música", "曲と一緒に", "음악과 함께") \
    X("When the note sounds play. Takes effect at the next song.", "Quando os sons das notas tocam. Vale a partir da próxima música.", "Cuándo suenan las notas. Se aplica desde la próxima canción.", "キー音が鳴るタイミング。次の曲から反映されます。", "키음이 나는 시점. 다음 곡부터 적용됩니다.") \
    X("Calibrate audio & video", "Calibrar áudio e vídeo", "Calibrar audio y vídeo", "音声と映像の調整", "오디오·비디오 보정") \
    X("Original", "Original", "Original", "オリジナル", "원본") \
    X("On", "Ligado", "Activado", "オン", "켜기") \
    X("Off", "Desligado", "Desactivado", "オフ", "끄기") \
    X("Normal", "Normal", "Normal", "通常", "보통") \
    X("Low", "Baixo", "Bajo", "低", "낮음") \
    X("Medium", "Médio", "Medio", "中", "중간") \
    X("High", "Alto", "Alto", "高", "높음") \
    X("Auto", "Automático", "Automático", "自動", "자동") \
    X("Counts (original)", "Conta (original)", "Cuenta (original)", "有効（原作）", "인정 (원본)") \
    X("Strict (BREAK)", "Rígido (BREAK)", "Estricto (BREAK)", "厳格（BREAK）", "엄격 (BREAK)") \
    X("Fixed", "Fixo", "Fijo", "固定", "고정") \
    X("Unlimited", "Sem limite", "Sin límite", "無制限", "제한 없음") \
    X("Check >", "Procurar >", "Buscar >", "確認 >", "확인 >") \
    X("Set keys >", "Definir teclas >", "Elegir teclas >", "キー設定 >", "키 설정 >") \
    X("Set buttons >", "Definir botões >", "Elegir botones >", "ボタン設定 >", "버튼 설정 >") \
    X("Open >", "Abrir >", "Abrir >", "開く >", "열기 >") \
    X("D-pad up", "Direcional cima", "Cruceta arriba", "方向キー上", "방향키 위") \
    X("D-pad down", "Direcional baixo", "Cruceta abajo", "方向キー下", "방향키 아래") \
    X("D-pad left", "Direcional esquerda", "Cruceta izquierda", "方向キー左", "방향키 왼쪽") \
    X("D-pad right", "Direcional direita", "Cruceta derecha", "方向キー右", "방향키 오른쪽") \
    X("Cross", "Cruz", "Cruz", "×ボタン", "× 버튼") \
    X("Circle", "Círculo", "Círculo", "丸ボタン", "동그라미 버튼") \
    X("Square", "Quadrado", "Cuadrado", "四角ボタン", "네모 버튼") \
    X("Triangle", "Triângulo", "Triángulo", "三角ボタン", "세모 버튼") \
    X("Stick left", "Analógico esquerda", "Stick izquierda", "スティック左", "스틱 왼쪽") \
    X("Stick right", "Analógico direita", "Stick derecha", "スティック右", "스틱 오른쪽") \
    X("Trigger L (LT)", "Gatilho L (LT)", "Gatillo L (LT)", "トリガーL (LT)", "트리거 L (LT)") \
    X("Trigger R (RT)", "Gatilho R (RT)", "Gatillo R (RT)", "トリガーR (RT)", "트리거 R (RT)") \
    X("Spin the stick (hold)", "Girar analógico (segurar)", "Girar el analógico (mantener)", "スティック回転（長押し）", "스틱 돌리기 (누르고 있기)") \
    X("Not used in songs", "Sem uso na música", "Sin uso en canciones", "曲中は未使用", "곡 중 미사용") \
    X("Track 1", "Track 1", "Track 1", "Track 1", "Track 1") \
    X("Turntable or stick left", "Vinil ou alavanca: esq.", "Vinilo o stick: izq.", "ターンテーブル/スティック左", "턴테이블/스틱 왼쪽") \
    X("Turntable or stick right", "Vinil ou alavanca: dir.", "Vinilo o stick: der.", "ターンテーブル/スティック右", "턴테이블/스틱 오른쪽") \
    X("Analog trigger L", "Gatilho analógico E", "Gatillo analógico I", "アナログトリガーL", "아날로그 트리거 L") \
    X("Analog trigger R", "Gatilho analógico D", "Gatillo analógico D", "アナログトリガーR", "아날로그 트리거 R") \
    X("Spin the stick", "Girar a alavanca", "Girar el stick", "スティック回転", "스틱 돌리기") \
    X("Fever", "Fever", "Fever", "フィーバー", "피버") \
    X("Pause", "Pausa", "Pausa", "ポーズ", "일시정지") \
    X("Restore default buttons", "Restaurar os botões padrão", "Restaurar los botones", "初期設定に戻す", "기본 버튼으로 복원") \
    X("Restore default keys", "Restaurar teclas padrão", "Restaurar teclas predeterminadas", "初期設定のキーに戻す", "기본 키로 복원") \
    X("Press a button (Esc cancels).", "Aperte um botão (Esc cancela).", "Pulsa un botón (Esc cancela).", "ボタンを押してください（Escで取消）", "버튼을 누르세요 (Esc: 취소)") \
    X("Press a key (Esc cancels).", "Pressione uma tecla (Esc cancela).", "Pulsa una tecla (Esc cancela).", "キーを押してください（Escで取消）", "키를 누르세요 (Esc: 취소)") \
    X("That key cannot be used.", "Essa tecla não pode ser usada.", "Esa tecla no se puede usar.", "そのキーは使えません。", "사용할 수 없는 키입니다.") \
    X("Restart the game", "Reiniciar o jogo", "Reiniciar el juego", "ゲームを再起動", "게임 다시 시작") \
    X("Open the launcher", "Abrir o launcher", "Abrir el launcher", "ランチャーを開く", "런처 열기") \
    X("The game closes and the launcher opens it again.", "O jogo fecha e o launcher o abre de novo.", "El juego se cierra y el launcher lo abre de nuevo.", "ゲームを終了し、ランチャーがもう一度起動します。", "게임이 종료되고 런처가 다시 실행합니다.") \
    X("Takes effect after restarting the game.", "Vale depois de reiniciar o jogo.", "Se aplica al reiniciar el juego.", "ゲームの再起動後に反映されます。", "게임을 다시 시작하면 적용됩니다.") \
    X("Quit the game?", "Sair do jogo?", "¿Salir del juego?", "ゲームを終了しますか？", "게임을 종료할까요?") \
    X("Restart the game?", "Reiniciar o jogo?", "¿Reiniciar el juego?", "ゲームを再起動しますか？", "게임을 다시 시작할까요?") \
    X("Restart to apply the changes?", "Reiniciar para aplicar as mudanças?", "¿Reiniciar para aplicar los cambios?", "変更を反映するため再起動しますか？", "변경 사항을 적용하려면 다시 시작할까요?") \
    X("YES", "SIM", "SÍ", "はい", "예") \
    X("NO", "NÃO", "NO", "いいえ", "아니요") \
    X("RESTART", "REINICIAR", "REINICIAR", "再起動", "다시 시작") \
    X("CANCEL", "CANCELAR", "CANCELAR", "キャンセル", "취소") \
    X("UPDATE", "ATUALIZAR", "ACTUALIZAR", "更新", "업데이트") \
    X("LATER", "DEPOIS", "DESPUÉS", "あとで", "나중에") \
    X("OK", "OK", "OK", "OK", "OK") \
    X("Back", "Voltar", "Volver", "戻る", "뒤로") \
    X("Network", "Rede", "Red", "通信", "네트워크") \
    X("Player name", "Nome do jogador", "Nombre del jugador", "プレイヤー名", "플레이어 이름") \
    X("Own server", "Servidor próprio", "Servidor propio", "自分のサーバー", "개인 서버") \
    X("Profile name", "Nome do perfil", "Nombre del perfil", "プロフィール名", "프로필 이름") \
    X("Server list", "Lista oficial", "Lista oficial", "公式リスト", "공식 목록") \
    X("Rival lane", "Pista do rival", "Pista del rival", "相手のレーン", "상대 레인") \
    X("Response time", "Tempo de resposta", "Tiempo de respuesta", "応答時間", "응답 시간") \
    X("Not a valid name.", "Nome inválido.", "Nombre no válido.", "その名前は使えません。", "사용할 수 없는 이름입니다.") \
    X("Not a valid address.", "Endereço inválido.", "Dirección no válida.", "アドレスが正しくありません。", "올바른 주소가 아닙니다.") \
    X("Empty: the name of your profile.", "Vazio: o nome do seu perfil.", "Vacío: el nombre de tu perfil.", "空欄：プロフィールの名前を使います。", "비우면 프로필 이름을 씁니다.") \
    X("IP:port. Empty: the server list.", "IP:porta. Vazio: a lista oficial.", "IP:puerto. Vacío: la lista oficial.", "IP:ポート　空欄：公式リストを使います。", "IP:포트. 비우면 공식 목록을 씁니다.") \
    X("Version %s is available", "A versão %s está disponível", "La versión %s está disponible", "バージョン %s があります", "%s 버전이 있습니다") \
    X("Checking for updates...", "Procurando atualizações...", "Buscando actualizaciones...", "更新を確認しています...", "업데이트 확인 중...") \
    X("You have the latest version.", "Você já tem a versão mais recente.", "Ya tienes la versión más reciente.", "最新バージョンです。", "최신 버전입니다.") \
    X("Could not check for updates.", "Não foi possível procurar atualizações.", "No se pudieron buscar actualizaciones.", "更新を確認できませんでした。", "업데이트를 확인하지 못했습니다.") \
    X("Downloads it, then recompiles the game (a few minutes).", "Baixa e recompila o jogo (alguns minutos).", "La descarga y recompila el juego (unos minutos).", "ダウンロードしてゲームを再コンパイルします（数分）。", "내려받은 뒤 게임을 다시 컴파일합니다 (몇 분).") \
    X("Check the internet connection.", "Verifique a conexão com a internet.", "Comprueba la conexión a internet.", "インターネット接続を確認してください。", "인터넷 연결을 확인하세요.") \
    X("Press", "Aperte", "Pulsa", "", "") \
    X("for options", "para opções", "para opciones", "でオプション", "으로 옵션 열기") \
    X("to go to launcher", "para o launcher", "para el launcher", "でランチャーへ", "으로 런처 열기") \
    X("to go back", "para voltar", "para volver", "で戻る", "으로 돌아가기") \
    X("To play Link Disc, open the Black Square", "Para jogar o Link Disc, abra o Black Square", "Para jugar Link Disc, abre Black Square", "Link Discで遊ぶには、Black Squareを開いて", "Link Disc를 하려면 Black Square를 열고") \
    X("and choose Link Disc in its menu.", "e escolha Link Disc no menu dele.", "y elige Link Disc en su menú.", "メニューでLink Discを選んでください。", "메뉴에서 Link Disc를 선택하세요.") \
    X("Link Disc needs both games.", "O Link Disc precisa dos dois jogos.", "Link Disc necesita los dos juegos.", "Link Discには両方のゲームが必要です。", "Link Disc에는 두 게임이 모두 필요합니다.") \
    X("This room uses different songs:", "Esta sala usa músicas diferentes:", "Esta sala usa canciones distintas:", "この部屋は曲が異なります:", "이 방은 곡 구성이 다릅니다:") \
    X("This room uses another version of the game.", "Esta sala usa outra versão do jogo.", "Esta sala usa otra versión del juego.", "この部屋はゲームのバージョンが異なります。", "이 방은 게임 버전이 다릅니다.") \
    X("Use the same version on both.", "Use a mesma versão nos dois.", "Usad la misma versión en los dos.", "両方で同じバージョンを使ってください。", "두 기기에서 같은 버전을 사용하세요.") \
    X("The match ended because", "A partida terminou porque", "La partida terminó porque", "ゲームを離れたため、", "게임에서 나갔기 때문에") \
    X("you left the game.", "você saiu do jogo.", "saliste del juego.", "対戦が終了しました。", "대전이 종료되었습니다.") \
    X("How do you want to play?", "Como você quer jogar?", "¿Cómo quieres jugar?", "どうやって遊びますか？", "어떻게 플레이할까요?") \
    X("Local network", "Rede local", "Red local", "ローカルネットワーク", "로컬 네트워크") \
    X("Who can join this room?", "Quem pode entrar nesta sala?", "¿Quién puede entrar en esta sala?", "この部屋に入れる人は？", "누가 이 방에 들어올 수 있나요?") \
    X("Public: anyone", "Pública: qualquer pessoa", "Pública: cualquiera", "公開：誰でも", "공개: 누구나") \
    X("Private: only with the code", "Privada: só com o código", "Privada: solo con el código", "非公開：コードが必要", "비공개: 코드 필요") \
    X("Enter a code", "Entrar com código", "Entrar con código", "コードで入る", "코드로 입장") \
    X("Enter the room code", "Digite o código da sala", "Escribe el código de la sala", "部屋のコードを入力", "방 코드를 입력하세요") \
    X("Looking for the room...", "Procurando a sala...", "Buscando la sala...", "部屋を探しています...", "방을 찾는 중...") \
    X("No room has this code.", "Nenhuma sala tem esse código.", "Ninguna sala tiene ese código.", "このコードの部屋はありません。", "이 코드의 방이 없습니다.") \
    X("Check it with your friend.", "Confira com seu amigo.", "Compruébalo con tu amigo.", "友だちに確認してください。", "친구에게 확인하세요.") \
    X("The room is busy.", "A sala está ocupada.", "La sala está ocupada.", "部屋は使用中です。", "방이 사용 중입니다.") \
    X("Too many wrong codes.", "Muitos códigos errados.", "Demasiados códigos incorrectos.", "コードの間違いが多すぎます。", "잘못된 코드가 너무 많습니다.") \
    X("Wait a minute and try again.", "Espere um minuto e tente de novo.", "Espera un minuto e inténtalo de nuevo.", "1分ほど待ってから再試行してください。", "1분 후 다시 시도하세요.") \
    X("This code is for another game.", "Esse código é de outro jogo.", "Ese código es de otro juego.", "別のゲームのコードです。", "다른 게임의 코드입니다.") \
    X("This room is on another server.", "Essa sala está em outro servidor.", "Esa sala está en otro servidor.", "別のサーバーの部屋です。", "다른 서버의 방입니다.") \
    X("The options are now in OPTION.", "As opções agora ficam em OPTION.", "Las opciones ahora están en OPTION.", "設定はOPTIONに移りました。", "설정은 이제 OPTION에 있습니다.") \
    X("Confirm on OPTION to open them.", "Confirme em OPTION para abri-las.", "Confirma en OPTION para abrirlas.", "OPTIONで決定すると開きます。", "OPTION에서 확인을 누르면 열립니다.") \
    X("Your IP address is visible", "O seu endereço IP é visível", "Tu dirección IP será visible", "あなたのIPアドレスは", "당신의 IP 주소가") \
    X("to the server.", "para o servidor.", "para el servidor.", "サーバーに表示されます。", "서버에 공개됩니다.") \
    X("to the servers.", "para os servidores.", "para los servidores.", "各サーバーに表示されます。", "각 서버에 공개됩니다.") \
    X("Servers from the official list.", "Servidores da lista oficial.", "Servidores de la lista oficial.", "公式リストのサーバー", "공식 목록의 서버") \
    X("No Link Disc charts: one player has no Black Square.", "Sem as dificuldades do Link Disc: um dos dois não tem o Black Square.", "Sin las dificultades del Link Disc: uno de los dos no tiene Black Square.", "リンクディスクの譜面なし：片方にBlack Squareがありません。", "링크 디스크 채보 없음: 한쪽에 Black Square가 없습니다.") \
    X("Room code:", "Código da sala:", "Código de la sala:", "部屋コード：", "방 코드:") \
    X("Online", "Online", "En línea", "オンライン", "온라인") \
    X("Connecting to the server...", "Conectando ao servidor...", "Conectando con el servidor...", "サーバーに接続中...", "서버에 연결 중...") \
    X("No server is configured.", "Nenhum servidor configurado.", "No hay ningún servidor configurado.", "サーバーが設定されていません。", "설정된 서버가 없습니다.") \
    X("The server did not answer.", "O servidor não respondeu.", "El servidor no respondió.", "サーバーから応答がありません。", "서버가 응답하지 않습니다.") \
    X("Try again or use the local network.", "Tente de novo ou use a rede local.", "Inténtalo de nuevo o usa la red local.", "再試行するか、ローカルネットワークを使ってください。", "다시 시도하거나 로컬 네트워크를 사용하세요.") \
    X("The connection to the server was lost.", "A conexão com o servidor caiu.", "Se perdió la conexión con el servidor.", "サーバーとの接続が切れました。", "서버와의 연결이 끊어졌습니다.") \
    X("The server is full.", "O servidor está cheio.", "El servidor está lleno.", "サーバーが満員です。", "서버가 가득 찼습니다.") \
    X("Try again later.", "Tente de novo mais tarde.", "Inténtalo más tarde.", "しばらくしてから再試行してください。", "나중에 다시 시도하세요.") \
    X("The server uses another version.", "O servidor usa outra versão.", "El servidor usa otra versión.", "サーバーのバージョンが異なります。", "서버 버전이 다릅니다.") \
    X("Update the game.", "Atualize o jogo.", "Actualiza el juego.", "ゲームを更新してください。", "게임을 업데이트하세요.") \
    X("No local network was found.", "Nenhuma rede local foi encontrada.", "No se encontró ninguna red local.", "ローカルネットワークが見つかりません。", "로컬 네트워크를 찾을 수 없습니다.") \
    X("Linking discs...", "Conectando os discos...", "Enlazando los discos...", "ディスクを接続中...", "디스크 연결 중...") \
    X("Game screen", "Tela de jogo", "Pantalla de juego", "プレイ画面", "플레이 화면") \
    X("Video", "Vídeo", "Vídeo", "映像", "영상") \
    X("Audio", "Áudio", "Audio", "音声", "오디오") \
    X("General", "Geral", "General", "全般", "일반") \
    X("Exit", "Sair", "Salir", "終了", "나가기") \
    X("How the song screen looks.", "A aparência da tela de jogo.", "El aspecto de la pantalla de juego.", "プレイ画面の表示。", "플레이 화면 표시.") \
    X("Rules and extras.", "Regras e extras.", "Reglas y extras.", "ルールと追加機能。", "규칙과 추가 기능.") \
    X("Buttons, keys and control type.", "Botões, teclas e tipo de controle.", "Botones, teclas y tipo de control.", "ボタン、キー、操作タイプ。", "버튼, 키, 조작 타입.") \
    X("Image, frame rate and textures.", "Imagem, taxa de quadros e texturas.", "Imagen, fotogramas y texturas.", "画質、フレームレート、テクスチャ。", "화질, 프레임, 텍스처.") \
    X("Sound and calibration.", "Som e calibração.", "Sonido y calibración.", "サウンドと調整。", "소리와 보정.") \
    X("Online and local play.", "Jogo online e em rede local.", "Juego en línea y en red local.", "オンラインとローカル対戦。", "온라인 및 로컬 대전.") \
    X("Language, saving and the program.", "Idioma, salvamento e o programa.", "Idioma, guardado y el programa.", "言語、セーブ、プログラム。", "언어, 저장, 프로그램.") \
    X("Back to the title.", "Voltar ao título.", "Volver al título.", "タイトルに戻ります。", "타이틀로 돌아갑니다.") \
    X("Gear position", "Posição do gear", "Posición del gear", "ギアの位置", "기어 위치") \
    X("Left", "Esquerda", "Izquierda", "左", "왼쪽") \
    X("Center", "Centro", "Centro", "中央", "가운데") \
    X("Right", "Direita", "Derecha", "右", "오른쪽") \
    X("Where the gear is on the screen.", "Onde o gear fica na tela.", "Dónde aparece el gear en la pantalla.", "画面上のギアの位置。", "화면에서 기어의 위치.") \
    X("Combo display", "Exibição do combo", "Posición del combo", "コンボ表示", "콤보 표시") \
    X("Where the combo counter is shown.", "Onde o contador de combo aparece.", "Dónde aparece el contador de combo.", "コンボ数を表示する位置。", "콤보 수를 표시하는 위치.") \
    X("Fever style", "Estilo do fever", "Estilo del fever", "フィーバー演出", "피버 연출") \
    X("New", "Novo", "Nuevo", "新型", "신형") \
    X("Classic", "Clássico", "Clásico", "クラシック", "클래식") \
    X("Look of the Fever effect.", "Aparência do efeito de fever.", "Aspecto del efecto de fever.", "フィーバー演出の見た目。", "피버 효과의 모양.") \
    X("Difficulty", "Dificuldade", "Dificultad", "難易度", "난이도") \
    X("Easy", "Fácil", "Fácil", "イージー", "쉬움") \
    X("Hard", "Difícil", "Difícil", "ハード", "어려움") \
    X("Difficulty of the game.", "Dificuldade do jogo.", "Dificultad del juego.", "ゲームの難易度。", "게임 난이도.") \
    X("Control type", "Tipo de controle", "Tipo de control", "操作タイプ", "조작 타입") \
    X("Type A", "Tipo A", "Tipo A", "タイプA", "타입 A") \
    X("Type B", "Tipo B", "Tipo B", "タイプB", "타입 B") \
    X("Custom", "Personalizado", "Personalizado", "カスタム", "커스텀") \
    X("Button layout during songs.", "Disposição dos botões na música.", "Disposición de botones en las canciones.", "曲中のボタン配置。", "곡 중 버튼 배치.") \
    X("Sound output", "Saída de som", "Salida de sonido", "音の出力先", "소리 출력") \
    X("Speaker", "Alto-falante", "Altavoz", "スピーカー", "스피커") \
    X("Earphone", "Fone de ouvido", "Auriculares", "イヤホン", "이어폰") \
    X("Tune the sound for speakers or earphones.", "Ajusta o som para alto-falante ou fone.", "Ajusta el sonido para altavoz o auriculares.", "スピーカーかイヤホン向けに音を調整。", "스피커 또는 이어폰에 맞춰 조정.") \
    X("Language", "Idioma", "Idioma", "言語", "언어") \
    X("Language of the game.", "Idioma do jogo.", "Idioma del juego.", "ゲームの言語。", "게임 언어.") \
    X("Auto save", "Salvamento automático", "Guardado automático", "オートセーブ", "자동 저장") \
    X("Save progress automatically.", "Salva o progresso automaticamente.", "Guarda el progreso automáticamente.", "進行状況を自動でセーブします。", "진행 상황을 자동 저장합니다.") \
    X("Progress will not be saved.", "O progresso não será salvo.", "El progreso no se guardará.", "進行状況はセーブされません。", "진행 상황이 저장되지 않습니다.") \
    X("Track 2", "Track 2", "Track 2", "Track 2", "Track 2") \
    X("Track 3", "Track 3", "Track 3", "Track 3", "Track 3") \
    X("Track 4", "Track 4", "Track 4", "Track 4", "Track 4") \
    X("Track 5", "Track 5", "Track 5", "Track 5", "Track 5") \
    X("Track 6", "Track 6", "Track 6", "Track 6", "Track 6") \
    X("Speed Down / Track L", "Speed Down / Track L", "Speed Down / Track L", "Speed Down / Track L", "Speed Down / Track L") \
    X("Speed Up / Track R", "Speed Up / Track R", "Speed Up / Track R", "Speed Up / Track R", "Speed Up / Track R")

#define DIALOG_ROW(en, pt, es, ja, ko) { en, pt, es, ja, ko },
static const char *const k_dialog_text[][5] = { DIALOG_TEXTS(DIALOG_ROW) };

#endif
