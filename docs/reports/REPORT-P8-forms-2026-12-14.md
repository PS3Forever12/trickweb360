# P8 / L6, шаг 3 — формы, cookie, фрагменты и readyState

Путь проверки: нативный QuickJS-NG → Lexbor, хостовый стенд tools/host_p8_compat.c и tools/fixtures/p8/self-test.html.

| Пункт | Реализация | Проверка и границы |
|---|---|---|
| DocumentFragment | Создание в Lexbor, тип узла 11. appendChild и insertBefore переносят детей через существующую вставку Lexbor. | Исходный фрагмент пустеет. Проверяются совпадение обёрток и порядок соседей. |
| insertAdjacentHTML | Контекстный разбор тем же вызовом Lexbor, что у document.write. Четыре позиции обрабатываются в координатах дерева. | Четыре позиции и таблица с неявным tbody. Бюджет одного фрагмента 4096 байт. |
| insertAdjacentText | Вставка текстового узла в четыре позиции. | Строки с угловыми скобками сохраняются текстом. |
| readyState | loading во время начальных скриптов, interactive перед DOMContentLoaded, complete на первом tick до load. readystatechange отправляется на document при переходах. | Стенд фиксирует loading → interactive → complete. Как и в шаге 2, первый tick используется как сигнал готовности. |
| Формы | input/textarea/select.value, input.checked, снимок form.elements с именованным доступом, подготовка form.submit через штатный сериализатор и сброс сохранённых исходных значений. | submit освобождает подготовленный запрос, без сети и навигации. Reset восстанавливает value, checked и selected из снимка исходных контролов, с лимитом 256 записей и действующим бюджетом DOM. Событие reset отменяемое. Снимок form.elements включает input, textarea, select, button и внешние контроли с form=. |
| Cookie | Словарь name=value на время жизни одного контекста, максимум 64 имени и 4096 символов на пару. | После первого символа «;» атрибуты Path, Expires, Max-Age, Domain, Secure, SameSite, HttpOnly и любые другие игнорируются. Хранилище не связано с HTTP или диском. |

Геометрия, renderer_lexbor.c и раскладка не менялись. Консоль и XEX не использовались.

## Результат хоста

- Self-test: PASS 16/16, без FAIL. Начальный запуск live=1 scripts=1 ran=1 mutated=1, 6 мс.
- mutation: live=1 scripts=1 ran=1 mutated=1, 6 мс.
- plain: live=0 scripts=0 ran=0 mutated=0, 0 мс.
- exception: live=1 scripts=2 ran=1 mutated=1, 5 мс. Следующий скрипт отработал.
- while(true): live=0 scripts=1 ran=0 mutated=0, 26 мс. Стенд завершился с кодом 0.
