# P8 / L6, шаг 1 — инвентаризация JavaScript

| Узел | Что есть сейчас | Ограничение и точка входа |
|---|---|---|
| Цели сборки | Нативная TrickWeb360 при LEXBOR_DIR собирает xb360_quickjs и page_script.c. | gui-sources/native/CMakeLists.txt:70, 81–126. Отдельная цель NetSurf использует upstream javascript/none, scripts/build-netsurf-core.sh:115. Моста QuickJS ↔ LibDOM пока нет. |
| Создание и уничтожение | browser_script_start запускается через live_markup_open после разбора Lexbor. run_scripts_impl создаёт JS_NewRuntime3 и JS_NewContext при наличии подходящих скриптов. | renderer_lexbor.c:668–686, page_script.c:547 и далее. Одноразовый browser_run_scripts освобождает runtime сразу. У живой страницы browser_script_close отменяет fetch, освобождает таймеры, контекст и runtime при закрытии страницы. |
| window, document | window является globalThis. document предоставляет запросы по id и селекторам, createElement, createTextNode, body, documentElement. Есть innerHTML и MutationObserver для операций обёрток. | page_script.c, bootstrap; page_dom_bootstrap.h:262–291. document.write и window.location в этом мосте отсутствуют. |
| console, таймеры | Fallback console предоставляет пустые log/warn/error/info/debug/trace. Есть setTimeout, setInterval, отмена и requestAnimationFrame. | page_script.c:711–737 и browser_script_tick. rAF проходит по очереди таймеров. Это ограниченный цикл, по 24 слота и до 4 таймеров за проход. |
| События | После начальных скриптов синтетический DOMContentLoaded идёт в document и window, если остался бюджет. Клик по элементу идёт через nativeEvent к onclick и слушателям. Формы дают input/change/submit/invalid. | page_dom_bootstrap.h:54, 81–85, 293–304 и console.c:610–625. Свойство onload доступно для событий, но начальный вызов отправляет только DOMContentLoaded. Автоматический window load здесь отсутствует. |
| DOM → раскладка | Lexbor-операции ставят changed. console.c после изменения получает live_markup_snapshot, сериализует дерево и открывает новый layout, сохраняет scroll и заменяет кадр под mutex. | console.c:297–325, 610–625, 1173–1177. Это полная пересборка снапшота. NetSurf в этой цепочке не участвует. |
| Исключение и цикл | JS_GetException освобождает исключение. Начальный цикл может продолжить следующий скрипт. QuickJS interrupt ограничен 512 проверками и дедлайном. | page_script.c:47–49, 150–155, 395–398. Начальный бюджет VM 250 мс, взаимодействия 12 мс, heap JS 2 МиБ, stack 96 КиБ. Время предварительной загрузки скриптов входит в сводку и не ограничено дедлайном VM. |
| Сеть и модули | Живой контекст пытается подключить fetch/XHR. Установлен загрузчик модулей с import map. | page_script.c:500–538 и блок fetch bootstrap. Покрытие современных сайтов и модулей на этом шаге не проверялось. |

## Единственная новая строка

js: run фиксируется один раз на вызов browser_run_scripts или browser_script_start, включая выход без найденных скриптов. scripts — принятые в ограниченную очередь исходники, ran — успешные синхронные оценки и модули с уже выполненным Promise в момент возврата API. Отложенное исполнение модулей и поздние таймеры в ran не включены. live=1 означает ran>0. mutated фиксирует changed после начальных вызовов и ограниченного прохода jobs, без служебной разметки data-xbw-node. ms — время всего начального вызова в миллисекундах, включая загрузку и очистку одноразового контекста.

## Хост

| Вход | live / scripts / ran / mutated | ms | Наблюдение |
|---|---|---:|---|
| innerHTML | 1 / 1 / 1 / 1 | 3 | Снимок содержит новый b |
| Без скриптов | 0 / 0 / 0 / 0 | 0 | Живой снимок отсутствует, нативный путь использует исходный HTML |
| throw, затем innerHTML | 1 / 2 / 1 / 1 | 4 | Следующий скрипт и рендер-снимок доступны |
| while(true) | 0 / 1 / 0 / 0 | 25 | Вызов завершился, исходный текст сохранился |

Стенд вызвал штатные live_markup_open/snapshot/close с QuickJS и Lexbor. Для локального хоста дан путь системного CA. Xbox-ввод, сетевое поведение и NetSurf на этом стенде не проверены.

Два CPU-снимка HTMLayout 1280×720 для исходного HTML и резервного входа после отсутствующего JS-снимка совпали побитово. SHA-256 PNG ed4f7be8c8265d6f9cd81c4f5cc826f459c827ea5d4a076a3d92d20714597961. Это проверка резервного входа на Linux, отдельная от запуска консольного приложения.

## Проверка на Xbox

Сборка для проверки — нативный TrickWeb360 с Lexbor и QuickJS. Запустите HTTP-сервер из папки комплекта: `py -m http.server 8765 --bind 0.0.0.0 --directory web`. На Xbox через поле URL откройте `site:js:http://IP-ПК:8765/mutation.html`, затем plain.html и exception.html в том же режиме. Для каждого открытия ожидается одна строка js: run. mutation.html показывает Audit mutation, plain.html — Plain unchanged, exception.html — After exception. Весь журнал нужен для проверки контекста и штатного выхода.

Первый проход native остановился при компиляции layout_htmlayout.cpp:1619: старый заголовок HTMLayout не объявлял hl_document_hit_test_viewport, XEX на этом проходе не создан. Для продолжения используется изолированная сборка зависимости с патчами, уже закреплёнными в репозитории. Раскладка и исходники HTMLayout в проекте не менялись.

Одна кросс-сборка native TrickWeb360 на профиле HTMLayout из прежней сборочной конфигурации. XEX2, PowerPC big-endian, Xbox PE, ELF entry 0x827c3df0, 164 verified image pages. VSX=0.

SHA-256 XEX: `82888f8aa24f565f4c6dce5b7298cff37439edffe2fdc9be9cb74a041a69e81d`.
