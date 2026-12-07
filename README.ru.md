# Stimmverk

Stimmverk — вокальный синтезатор для Windows. Текст задаёт слова, клавиатура — мелодию и ритм. На каждую ноту может приходиться один слог, а в режиме SPEAK одной клавиши хватает на целую строку.

[English page](README.md) · [Руководство музыканта](manual/USAGE.ru.md) · [Player’s manual](manual/USAGE.en.md)

![Основная панель Stimmverk с начальной немецкой фразой в редакторе текста](manual/images/voice.png)

## Из мастерской

Меня вдохновили студийные опыты Флориана Шнайдера в Kraftwerk. В письмах инженеру Votrax Ричарду Ганьону он описывал, как подавал звук другого синтезатора на вход речевого тракта. Так у аккорда, сыгранного на клавишах, появлялась дикция. Отсюда в Stimmverk внешний вход. [Письма и схемы из архива Ганьона](https://www.juliensauctions.com/en/articles/florian-schneider-new-documents-reveal-the-dna-of-robot-pop)

В Stimmverk на **EXT INPUT** можно подать аккорд, сыгранный сэмплом **Choir** или **Strings** из Orchestron. Пока аккорд тянется, Stimmverk произносит на нём слова. Для меня это звук 1975 года.

Модель SV01 основана на дампе ПЗУ чипа Votrax SC-01. Его таблица фонем занимает 512 байт и содержит в том числе данные о длительности звуков.

У VT06 другая история. Его прототип, Votrax VS-6, — большой стоечный синтезатор с аналоговым речевым трактом. Доступного дампа для него нет. По патенту Ганьона я восстановил устройство тракта, а его звучание подбирал на слух по записям. Особенно пригодился немецкий счёт. В слове *zwei* чуть дольше держишь свист — и гласная уже по-другому ложится на долю.

## Машинный хор

В Stimmverk пять моделей голоса. VOICE — поющий формантный синтезатор. VT06 и VT06HF основаны на речевом тракте VS-6, а в основе SV01 и SV02 лежат чипы SC-01 и SSI-263A. Разницу между ними хорошо слышно в начале слова, пока согласная переходит в гласную.

За артикуляцию этих голосов отвечает собственный движок STIMMOTOR. Его устройство складывалось из исследований речевых чипов, аналоговых голосовых трактов и того, как певец переходит с ноты на ноту. В VOICE сохранились настройки формант, правила артикуляции и банки слов из JIANT, восходящего к Felucca Лео Куроситы и Hügelton Instruments.

В хоре голоса могут петь одну ноту и всё же вступать чуть вразнобой. Именно за эту разницу во времени отвечает ручка **Choir**. В слоге «ша» несколько коротких «ш» расходятся по стерео, если развести голоса ручкой **Image**. Затем остаётся общее, долгое «а».

## Скачать

**[Скачать STIMMVERK 1.0 для Windows x64 (VST3)](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64-Setup.exe)**

Установщик добавит плагин, словари и десять заводских пресетов. Образы SC-01 и SSI-263A загружаются отдельно во время установки. Обе загрузки включены по умолчанию.

[Переносимый ZIP](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64.zip) · [Исходники](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-v1.0-Source.zip) · [Контрольные суммы](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/SHA256SUMS.txt)

| Читать на GitHub | Скачать руководство |
| --- | --- |
| [Руководство на русском](manual/USAGE.ru.md) | [PDF на русском](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/manual/Stimmverk-RU.pdf) |
| [English manual](manual/USAGE.en.md) | [English PDF](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/manual/Stimmverk-EN.pdf) |

## Лицензия и поддержка

Все голоса и функции доступны бесплатно. Если хочется поддержать работу над инструментом, это можно сделать добровольным пожертвованием. STIMMVERK распространяется по **GPL-3.0-only**. В каждом публичном выпуске рядом со сборкой для Windows появится **Stimmverk-v…-Source.zip** с редактируемыми исходниками этой версии, инструкцией по сборке и лицензиями компонентов. Для получения исходников скачайте именно это вложение. Автоматические архивы GitHub содержат страницу инструмента и руководства.

[Лицензии шрифтов в PDF-руководствах](manual/FONT-NOTICES.txt)

Volgastimme / Alex Knip · Саратов
