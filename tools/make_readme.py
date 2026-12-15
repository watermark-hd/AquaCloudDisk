#!/usr/bin/env python3
"""README.md / README.ja.md と、ディスクイメージに入れる RTF を作る: python3 tools/make_readme.py

文を直すときは、このファイルの en と ja を直して実行する（できたファイルは直接編集しない）。
"""
import os
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
# 説明書：見出しは (1, 文)、本文は文字列。README.md と RTF を同じ元から作る
en=[(0,'AquaCloudDisk'),
'Different generations. Same cloud.',
'A lightweight Dropbox client for PowerPC Macs. Browse your own Dropbox, and upload and download files, right from Mac OS X Tiger.',
'AquaCloudDisk is an unofficial app. It is not made, endorsed or supported by Dropbox, Inc.',
'IMG:main.png',
(1,'What you need'),
['A PowerPC Mac with Mac OS X 10.4 Tiger','An internet connection','A Dropbox account','A phone, tablet or newer computer to log in to Dropbox. Browsers on old Macs often cannot open the login page.'],
'Tested on an iBook G4 and a PowerBook G4 with Mac OS X 10.4.11. It has not been tested on G3 or G5 Macs, or on Mac OS X 10.5 Leopard. Reports are welcome.',
(1,'Install'),
'Drag AquaCloudDisk to your Applications folder, then open it. Nothing else is needed.',
(1,'Connect to Dropbox'),
'IMG:login.png',
('n',['In AquaCloudDisk, click Connect. A QR code appears.','Scan the code with your phone. Log in to Dropbox on the page that opens, and allow access.','Dropbox shows a code. Copy it.','In AquaCloudDisk, click Next and scan the second QR code. Paste the code into the page that opens, and tap Send.']),
'Your phone must be on the same network as the Mac for step 4. If that is not possible, choose "Type it here" and type the code yourself.',
'If Mac OS X asks whether AquaCloudDisk may use your keychain, click Always Allow. You stay connected until you choose File > Disconnect.',
(1,'Use it'),
['To open a folder, double-click it.','To upload, drag files from the Finder into the window, or click Upload.','To download, drag files from the window to the Finder, or click Download.','If a file with the same name exists, you can keep both, skip it, or replace it. Nothing is replaced unless you choose Replace.'],
(1,'Good to know'),
['AquaCloudDisk does not sync folders automatically, and your Dropbox does not appear as a disk in the Finder.','Each file can be up to 2 GB. If the connection drops during a transfer, it continues from where it stopped.','Folders and packages (such as apps) cannot be uploaded. Put them in an archive first.','To delete files from Dropbox, select them and choose File > Delete (Command-Delete). They are also removed from your other devices and from anyone you share them with. For a limited time, you can restore them on the Dropbox website.','You cannot delete folders, or move or rename items on Dropbox.'],
(1,'If something goes wrong'),
['A secure connection could not be established: check the date and time in System Preferences. A wrong clock is a common cause.','The page for sending the code does not open: if the Mac\'s firewall is on, allow TCP port 48123, or choose "Type it here".','Authorization is invalid or has expired: click Connect and connect again.'],
(1,'Privacy'),
'AquaCloudDisk talks directly to Dropbox over HTTPS. The developer receives nothing: no files, no account details, no statistics. Your Dropbox password is never entered in the app. For details, choose Help > Privacy.',
(1,'Remove'),
'Choose File > Disconnect, then drag AquaCloudDisk to the Trash. Your files on Dropbox are not deleted.',
(1,'Website'),
'More apps for old Macs, by watermark_hd: https://oldmac.policy-log.jp/en',
(1,'License'),
'MIT License. Copyright (c) 2026 watermark_hd. Licenses for the included software are in Help > Licenses. Dropbox is a trademark of Dropbox, Inc.']
ja=[(0,'AquaCloudDisk'),
'世代は違っても、同じクラウド。',
'PowerPC Mac のための軽量な Dropbox クライアントです。普段お使いの Dropbox を Mac OS X Tiger から開き、ファイルを送ったり保存したりできます。',
'非公式アプリです。Dropbox, Inc. が開発・推奨・サポートするものではありません。',
(1,'必要なもの'),
['PowerPC の Mac と Mac OS X 10.4 Tiger','インターネット接続','Dropbox のアカウント','Dropbox にログインするための iPhone などのスマートフォン、または新しいパソコン（古い Mac のブラウザではログイン画面を開けないことが多いため）'],
'iBook G4 と PowerBook G4（どちらも Mac OS X 10.4.11）で動作を確認しています。G3・G5 の Mac と、Mac OS X 10.5 Leopard では未確認です。',
(1,'インストール'),
'AquaCloudDisk を「アプリケーション」フォルダにドラッグして開きます。ほかに必要なものはありません。',
(1,'Dropbox に接続する'),
('n',['「接続」を押すと、QR コードが出ます。','iPhone などで読み取り、開いたページで Dropbox にログインして許可します。','Dropbox に表示されたコードをコピーします。','AquaCloudDisk で「次へ」を押し、2 つ目の QR コードを読み取ります。開いたページにコードを貼り付けて「送信」を押します。']),
'手順 4 では、iPhone などが Mac と同じ LAN（Wi-Fi）につながっている必要があります。できないときは「手で入力」を選び、コードを入力してください。',
'キーチェーンの使用を確認されたら「常に許可」を選びます。「ファイル」メニューの「接続解除」を選ぶまで、接続は続きます。',
(1,'使い方'),
['フォルダを開く：ダブルクリックします。','送る：Finder からウインドウにファイルをドラッグするか、「アップロード」を押します。','保存する：ウインドウから Finder にドラッグするか、「ダウンロード」を押します。','同じ名前のファイルがあるときは「両方とも残す」「スキップ」「入れ替える」を選べます。「入れ替える」を選ばない限り、上書きしません。'],
(1,'知っておいていただきたいこと'),
['フォルダの自動同期はしません。Finder にディスクとして表示されることもありません。','1 つのファイルの上限は 2 GB です。転送中に通信が切れても、続きから再開します。','フォルダや、アプリなどのパッケージは送れません。先に圧縮してください。','Dropbox のファイルを削除するには、選んで「ファイル」メニューの「削除」（Command＋Delete）を選びます。同期しているほかの機器や、共有している相手の所からも消えます。しばらくの間は、Dropbox の Web サイトから元に戻せます。','フォルダの削除と、項目の移動・名前の変更はできません。'],
(1,'うまくいかないとき'),
['「安全な接続を確立できません」と出る：システム環境設定で日付と時刻を確かめてください。時計のずれがよくある原因です。','コードを送るページが開かない：Mac のファイアウォールが入っているときは TCP ポート 48123 を許可するか、「手で入力」を選んでください。','「認証が無効または期限切れです」と出る：「接続」を押して、つなぎ直してください。'],
(1,'プライバシー'),
'Dropbox と HTTPS で直接通信します。ファイル、アカウント情報、利用状況が開発者に送られることはありません。Dropbox のパスワードをアプリに入力することもありません。詳しくは「ヘルプ」の「プライバシー」をご覧ください。',
(1,'削除するには'),
'「ファイル」メニューの「接続解除」を選んでから、AquaCloudDisk をゴミ箱に入れます。Dropbox のファイルは削除されません。',
(1,'Web サイト'),
'古い Mac のためのアプリを配布しています: https://oldmac.policy-log.jp',
(1,'ライセンス'),
'MIT ライセンス。Copyright (c) 2026 watermark_hd。使用しているソフトウェアのライセンスは「ヘルプ」の「ライセンス」にあります。Dropbox は Dropbox, Inc. の商標です。']
def md(d,top):
    o=[]
    for x in d:
        if isinstance(x,list): o.append('\n'.join('- '+i for i in x))
        elif isinstance(x,tuple) and x[0]=='n': o.append('\n'.join('%d. %s'%(k+1,i) for k,i in enumerate(x[1])))
        elif isinstance(x,tuple):
            o.append('#'*(x[0]+1)+' '+x[1])
            if x[0]==0 and top: o.append(top)
        elif x.startswith('IMG:'): o.append('![%s](docs/images/%s)'%({'main.png':'The main window, showing folders and files in a Dropbox','login.png':'The Connect to Dropbox sheet, with a QR code'}[x[4:]],x[4:]))
        else: o.append(x)
    return '\n\n'.join(o)+'\n'
open('README.md','w').write(md(en,'[日本語](README.ja.md)')); open('README.ja.md','w').write(md(ja,'[English](README.md)'))
def esc(s): return ''.join(('\\'+c if c in '\\{}' else c) if ord(c)<128 else '\\u%d?'%(ord(c)-65536 if ord(c)>32767 else ord(c)) for c in s)
def rtf(d):
    o='{\\rtf1\\ansi\\ansicpg1252\\uc1{\\fonttbl{\\f0\\fswiss LucidaGrande;}}\n\\f0\\fs24\n'
    for x in d:
        if isinstance(x,list): o+=''.join('\\pard\\li360\\fi-200\\sa80 \\u8226? '+esc(i)+'\\par\n' for i in x)
        elif isinstance(x,tuple) and x[0]=='n': o+=''.join('\\pard\\li360\\fi-260\\sa80 %d. %s\\par\n'%(k+1,esc(i)) for k,i in enumerate(x[1]))
        elif isinstance(x,tuple): o+='\\pard\\sb240\\sa100\\b\\fs%d %s\\b0\\fs24\\par\n'%((40,28)[x[0]],esc(x[1]))
        elif not x.startswith('IMG:'): o+='\\pard\\sa120 '+esc(x)+'\\par\n'
    return o+'}\n'
open('src/dist/Read Me.rtf','w').write(rtf(en)); open('src/dist/お読みください.rtf','w').write(rtf(ja))
