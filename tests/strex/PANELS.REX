/* PANELS.REX - opens the control panel and one of its extensions
 *   RX PANELS number (1 is the first icon) */
options results
arg n .
if n = '' then n = 1
address 'AES.1'
do 200
    'MENU Desk "Desktop info"'          /* is the desktop there? */
    if rc = 0 then leave
    call delay 10
end
call delay 100
'PRESS OK'
call delay 50
'MENU Desk "Control Panel"'
say 'panel' rc
call delay 150
'WINDOWS'
say result
parse var result h id x y w hh rest '0A'x .
/* one icon in each row of 33 pixels (in 640 x 200); four of them are shown */
do while n > 4
    call mouseclick x + 244, y + 178    /* the arrow at the bottom */
    call delay 40
    n = n - 1
end
call mouseclick x + 100, y + 38 + 33 * n, 'LEFT', 2
exit
