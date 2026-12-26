# Shadow Note for PC

دفتر ملاحظات للكمبيوتر (Windows ثم Linux)، وهو نفسه **خادم المزامنة** للآيباد ونسخة الويب. مكتوب بـ C++ و Qt 6.

A note-taking app for Windows and Linux that is also the sync server for the iPad and web versions of Shadow Note.

## ماذا فيه

- حقائب ← مجموعات ← دفاتر ← أقسام ← صفحات، بثلاثة أعمدة وشريط أدوات (Home / Insert / Draw / View)
- صفحة من 6 × 3 أوراق A4 مع أنماط التسطير وألوان الصفحة و7 ثيمات
- حبر (أقلام بالضغط، تظليل، ممحاة، لاسو، أشكال، مسطرة، عجلة أدوات)، ومربعات نص عربي/إنجليزي، وصور، وقوالب
- جداول مع شريط Table خاص بها (إضافة وحذف ودمج وتقسيم وتظليل واتجاه)، ومعادلات LaTeX، ولصق إجابات ChatGPT وغيره (Markdown ومعادلات وجداول) منسّقة
- اختصارات الكتابة: `Ctrl+Shift` من يمين لوحة المفاتيح أو يسارها لاتجاه الكتابة، `Ctrl+Alt+C` و`Ctrl+Alt+V` لنسخ شكل النص ولصقه، `Ctrl+Shift+V` للصق النص وحده، `Alt+=` لمعادلة
- استيراد صفحات OneNote (ملفات `.one`) بحبرها وصورها ونصها وجداولها وورقها: Insert ← OneNote، أو سحب الملف إلى الصفحة
- PDF مع الكتابة فوقه، طباعة وحفظ PDF
- عرض مقسوم، بحث، سلة محذوفات، نسخ احتياطية يومية

التفاصيل وما لم يكتمل بعد: [docs/PLAN.md](docs/PLAN.md). شكل البيانات على القرص: [docs/FORMAT.md](docs/FORMAT.md).

## البناء على Windows

يلزم Visual Studio 2022 (C++) و Qt 6.8 مع الوحدتين `qtwebsockets` و `qtpdf`، و[qpdf 12](https://github.com/qpdf/qpdf/releases) (ملف `msvc64.zip` مفكوكاً في `C:\qpdf`) لتبقى صفحات PDF متجهة عند التصدير.

```powershell
.\build.ps1 -Deploy
```

البرنامج يظهر في `dist\ShadowNote.exe`. إذا كان Qt في مكان آخر مرّر `-Qt <المسار>`.

## Linux

البناء التلقائي في GitHub Actions يُنتج ملف `ShadowNote-x86_64.AppImage`. للبناء يدوياً (مع `libqpdf-dev`):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64
cmake --build build --parallel
```

## المزامنة

- افتح Settings ← Sync server لترى **رمز الاقتران** وعنوان الشبكة، وأدخلهما في الآيباد أو الويب (Settings ← Sync).
- المنفذ الافتراضي 8787.
- من خارج البيت: ثبّت Tailscale على الجهازين ثم شغّل `tailscale serve --bg 8787` على الكمبيوتر.

### الانتقال من خادم Node القديم

1. أوقف `shadow-sync.js`.
2. انسخ مجلد `shadow-data` احتياطياً.
3. في البرنامج: Settings ← Storage ← **Use another folder…** واختر `server/shadow-data`، ثم أغلق البرنامج وافتحه.

يبقى رمز الاقتران والملاحظات كما هي.

## أين تُحفظ الملاحظات

`Documents/Shadow Note/shadow-data`: كل صفحة ملف مستقل، وفي `backups` آخر 14 نسخة يومية.

خيارات التشغيل: `ShadowNote [--tray] [--data <folder>] [file.pdf | file.one]`

## الاختبارات

```powershell
node tests\sync_test.mjs build\Release\snserve.exe
```

```powershell
.\build\Release\ui_test.exe
```

```powershell
.\build\Release\text_test.exe
```

`ui_test` يحتاج مجلد `bin` الخاص بـ Qt في `PATH`.

## الخطوط

IBM Plex Sans Arabic و Noto Naskh Arabic و JetBrains Mono مضمّنة في البرنامج (رخصة OFL، النصوص في `resources/fonts`). أي ملف TTF/OTF في مجلد `fonts` بجانب البرنامج يُحمّل أيضاً.
