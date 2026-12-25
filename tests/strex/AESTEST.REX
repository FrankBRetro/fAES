/* AESTEST.REX - tests the AES and the desktop through the AES's own port.
 *   RX AESTEST [log file]
 * Needs REXXD.  It works on the workspace that is shown and leaves things as
 * they were.  The result is in C:\AESTEST.TXT, PASS or FAIL for each step.
 * This file is distributed under the GPL, version 2 or at your option any
 * later version.  See doc/license.txt for details. */
options results
parse arg log .
if log = '' then log = 'C:\AESTEST.TXT'
call open 'log', log, 'W'
pass = 0
fail = 0
nl = '0A'x
address 'AES.1'

'VERSION'
call check 'version', rc = 0 & left(result, 3) = 'AES', result

'FOO'
call check 'unknown', rc = 20, 'rc' rc

do 100                                  /* it may still be starting */
    'APPS'
    apps = result
    parse value line(apps, 'EMUDESK') with . . menu .
    if menu = 'A' | menu = '-' then leave
    call delay 25
end
call delay 100
call check 'apps', pos('EMUDESK', apps) > 0, translate(apps, ';', nl)
desk = word(line(apps, 'EMUDESK'), 1)

'WORKSPACES'
call check 'workspaces', pos(' A ', result) > 0, translate(result, ';', nl)
'WORKSPACE'
here = result

/* the desktop's menu bar */
call todesk
'MENU'
menu = result
call check 'menu list', pos('Desktop info', menu) > 0, words(translate(menu, ' ', nl)) 'words'
'MENU Nothing Here'
call check 'no such menu', rc = 10, 'rc' rc

/* its dialog: the AES goes on working while it is there */
'MENU Desk "Desktop info"'
call check 'choose', rc = 0, 'rc' rc
call waitfor 'DIALOG', 'OK'
'DIALOG'
call check 'dialog', rc = 0 & pos('EmuTOS', result) > 0, line(result, 'OK')
'MENU File Close'
call check 'has to wait', rc = 5, 'rc' rc
'PRESS NoSuchButton'
call check 'no such button', rc = 10, 'rc' rc
'PRESS OK'
call check 'press', rc = 0, 'rc' rc
call waitgone 'DIALOG'
call check 'dialog gone', gone, ''

/* a window of the desktop */
address 'DESK.1' 'OPEN C:\'
if rc = 0 then do
    call waitfor 'WINDOWS', 'C:\'
    'WINDOWS'
    w = line(result, 'C:\')
    parse var w h id x y ww hh state title
    call check 'window', h > 0 & id = desk, w
    'WINDOW' h 'MOVE' x + 16 y + 8
    call delay 50
    'WINDOWS'
    parse value line(result, 'C:\') with . . nx ny .
    call check 'move', ny = y + 8, nx ny
    'WINDOW' h 'SIZE 300 120'
    call delay 50
    'WINDOWS'
    parse value line(result, 'C:\') with . . . . nw nh .
    call check 'size', abs(nw - 300) < 32, nw nh
    'WINDOW' h 'ICONIFY'
    call check 'iconify', rc = 0, 'rc' rc
    'WINDOWS'
    parse value line(result, 'C:\') with . . . . iw ih s .
    call check 'is an icon', s = 'I' & iw < nw, iw ih s
    address 'DESK.1' 'WINDOWS'
    call check 'does not know', pos('C:\', result) > 0, result
    'WINDOW' h 'OPEN'
    call delay 25
    'WINDOWS'
    parse value line(result, 'C:\') with . . . . iw ih s .
    call check 'open again', iw = nw & ih = nh, iw ih s
    'WINDOW' h 'CLOSE'
    call delay 100
    'WINDOWS'
    if line(result, 'C:\') ~= '' then do      /* a folder closes in steps */
        address 'DESK.1' 'CLOSE ALL'
        call delay 50
        'WINDOWS'
    end
    call check 'closed', line(result, 'C:\') = '', ''
end
else call check 'DESK.1', 0, 'no such port, or rc' rc

/* a workspace */
'WORKSPACE NEW'
n = result                              /* 'call' forgets it */
call check 'new workspace', rc = 0, n
if rc = 0 then do
    call delay 250
    'WORKSPACE'
    call check 'is shown', result = n, result
    /* two desktops look at the same folder; one hears of what the other sees */
    address 'DESK.1' 'OPEN C:\'
    address 'DESK.2' 'OPEN C:\'
    call check 'second desktop', rc = 0, 'rc' rc
    call makedir 'C:\AESTEST.DIR'
    address 'DESK.1' 'SELECT AESTEST.DIR'
    call check 'not yet', result = 0, result
    address 'DESK.2' 'REFRESH C:\'
    call delay 50
    address 'DESK.1' 'SELECT AESTEST.DIR'
    call check 'hears of it', result = 1, result
    address 'DESK.1' 'SELECTED'
    call check 'selected', result = 'AESTEST.DIR', result
    /* delete it as the user would, in the workspace that is shown */
    address 'DESK.2' 'SELECT AESTEST.DIR'
    'MENU File Delete'
    call check 'delete', rc = 0, 'rc' rc
    call waitfor 'DIALOG', 'OK'
    'PRESS OK'
    call waitgone 'DIALOG'
    call delay 50
    address 'DESK.1' 'SELECT AESTEST.DIR'
    call check 'hears of that', result = 0, result
    address 'DESK.1' 'CLOSE ALL'
    'WORKSPACE' here
    call delay 25
    'WORKSPACE CLOSE' n
    call check 'close it', rc = 0, 'rc' rc
    do 40
        'WORKSPACES'
        if line(result, n '') = '' then leave
        call delay 10
    end
    call check 'gone', line(result, n '') = '', translate(result, ';', nl)
end

call writeln 'log', 'DONE pass='pass 'fail='fail
call close 'log'
say 'passed:' pass 'failed:' fail
exit fail * 5

check:
    parse arg what, ok, note
    if ok then do; pass = pass + 1; r = 'PASS'; end
    else do; fail = fail + 1; r = 'FAIL'; end
    call writeln 'log', r left(what, 16) note
    say r left(what, 16) left(note, 50)
    return

/* the line of a list with that text in it */
line: procedure expose nl
    parse arg list, text
    list = nl || list || nl
    p = pos(text, list)
    if p = 0 then return ''
    s = lastpos(nl, list, p) + 1
    if s > p then s = p
    return substr(list, s, pos(nl, list, p) - s)

waitfor:
    parse arg cmd, text
    do 60
        cmd
        if rc = 0 then if pos(text, result) > 0 then return
        call delay 5
    end
    return

waitgone:
    parse arg cmd
    gone = 1
    do 60
        cmd
        if rc = 5 then return
        call delay 5
    end
    gone = 0
    return

/* make the desktop the active program */
todesk:
    'MENU'
    if pos('Desktop info', result) = 0 then do
        'APP EMUDESK'
        call delay 25
    end
    return
