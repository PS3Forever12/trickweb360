import sys, shutil, datetime
from pathlib import Path

NATIVE = Path('/root/xb360-web-src/XB360-WEB-SRC/gui-sources/native')
ts = datetime.datetime.now().strftime('%H%M%S')
pc = NATIVE / 'console.c'
shutil.copy(pc, pc.with_suffix(pc.suffix + '.bak-alive-race-' + ts))
print('backup:', pc.with_suffix(pc.suffix + '.bak-alive-race-' + ts).name)
c = pc.read_text(encoding='utf-8')

def sub(label, old, new):
    global c
    n = c.count(old)
    if n != 1:
        print(f'FAIL [{label}]: {n}')
        sys.exit(1)
    c = c.replace(old, new, 1)
    print('ok:', label)

sub('alive around create',
    '''    bool started = pthread_attr_setstacksize(&attributes, 4 * 1024 * 1024) == 0 &&
                   pthread_create(thread, &attributes, navigate, nav) == 0;
    pthread_attr_destroy(&attributes);
    return started;''',
    '''    /* Test70: флаг «поток жив» ставится ДО pthread_create — иначе UI успевал
     * увидеть alive == false между созданием потока и началом его тела и
     * запускал второй поток на тот же nav.  Если поток не создался, флаг
     * обязательно снимаем, иначе навигация встанет навсегда. */
    atomic_store(&nav->alive, true);
    bool started = pthread_attr_setstacksize(&attributes, 4 * 1024 * 1024) == 0 &&
                   pthread_create(thread, &attributes, navigate, nav) == 0;
    if (!started)
        atomic_store(&nav->alive, false);
    pthread_attr_destroy(&attributes);
    return started;''')

pc.write_text(c, encoding='utf-8')
print('DONE')
