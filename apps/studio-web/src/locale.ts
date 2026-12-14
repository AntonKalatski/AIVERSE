import { useEffect, useState } from 'react';

/** Studio interface language. One setting for every Studio window and every plugin window. */
export type StudioLocale = 'en' | 'ru';
export const STUDIO_LOCALES: ReadonlyArray<{ id: StudioLocale; label: string }> = [
  { id: 'en', label: 'English' },
  { id: 'ru', label: 'Русский' },
];
const KEY = 'aiverse.studio.locale';
const EVENT = 'aiverse:locale-change';

export function isLocale(value: unknown): value is StudioLocale {
  return value === 'en' || value === 'ru';
}

export function readLocale(): StudioLocale {
  try {
    const stored = window.localStorage.getItem(KEY);
    return isLocale(stored) ? stored : 'en';
  } catch { return 'en'; }
}

export function saveLocale(locale: StudioLocale): void {
  try { window.localStorage.setItem(KEY, locale); } catch { /* private mode: this window only */ }
  document.documentElement.lang = locale;
  window.dispatchEvent(new CustomEvent(EVENT, { detail: locale }));
}

/** Calls back when this window or another Studio window (same origin, `storage` event) changes the language. */
export function observeLocale(callback: (locale: StudioLocale) => void): () => void {
  const local = (event: Event) => { const value = (event as CustomEvent).detail; if (isLocale(value)) callback(value); };
  const other = (event: StorageEvent) => { if (event.key === KEY) { const value = readLocale(); document.documentElement.lang = value; callback(value); } };
  window.addEventListener(EVENT, local);
  window.addEventListener('storage', other);
  return () => { window.removeEventListener(EVENT, local); window.removeEventListener('storage', other); };
}

export function useLocale(): StudioLocale {
  const [locale, setLocale] = useState(readLocale);
  useEffect(() => observeLocale(setLocale), []);
  return locale;
}

/** Catalog text keyed by language: the Studio language, then English, then any. */
export function pickText(texts: Record<string, string> | undefined, locale: StudioLocale, fallback = ''): string {
  if (!texts) return fallback;
  return texts[locale] || texts.en || Object.values(texts)[0] || fallback;
}

/** Plugin locale protocol (aiverse-panel-1 windows, see docs/handoff/studio-html5/plugin-windows.md):
 * the panel posts {type:'aiverse:get-locale'} to its parent; Studio answers {type:'aiverse:locale', locale}
 * and sends the same message again on every change. A panel that gets no answer uses 'en'. */
export const LOCALE_REQUEST = 'aiverse:get-locale';
export const LOCALE_MESSAGE = 'aiverse:locale';
export function localeMessage(locale: StudioLocale) { return { type: LOCALE_MESSAGE, locale } as const; }
export function isLocaleRequest(data: unknown): boolean {
  return !!data && typeof data === 'object' && (data as { type?: unknown }).type === LOCALE_REQUEST;
}

type Strings = Record<string, string>;
/** Shell strings. Missing Russian entries fall back to English. */
const RU: Strings = {
  'File': 'Файл', 'Edit': 'Правка', 'Window': 'Окно',
  'Hierarchy':'Иерархия', 'Inspector':'Инспектор', 'Assets':'Ресурсы', 'Console':'Консоль', 'Agent':'Агент',
  'Scene & Editing':'Сцена и редактирование', 'World & Terrain':'Мир и рельеф',
  'Rendering & Materials':'Рендеринг и материалы', 'Effects & Environment':'Эффекты и окружение',
  'Animation & Rigging':'Анимация и риггинг', 'Characters':'Персонажи', 'Assets & Modeling':'Ресурсы и моделирование',
  'Gameplay & Logic':'Игра и логика', 'Runtime & Diagnostics':'Выполнение и диагностика', 'Project & Publishing':'Проект и публикация',
  'Focus graph':'Развернуть граф', 'Restore graph':'Свернуть граф', 'Compact nodes':'Компактные узлы',
  'Trace branch':'Подсветить ветвь', 'Minimap':'Мини-карта', 'Asset thumbnail size':'Размер миниатюр',
  'Group scene objects by':'Группировка объектов', 'Scene order':'Порядок сцены',
  'Type':'Тип', 'Owner → type':'Владелец → тип',
  'Undo panel move':'Отменить перенос панели',
  'Before':'Перед',
  'Last tab':'В конец',
  'Tab with':'Вкладка рядом с',
  'Add tab':'Добавить вкладку',
  'Split':'Разделить',
  'left':'слева',
  'right':'справа',
  'top':'сверху',
  'bottom':'снизу',
  'Pin assets':'Закрепить ресурсы', 'Unpin assets':'Открепить ресурсы',
  'Hide assets':'Скрыть ресурсы','Show assets':'Показать ресурсы','Maps':'Карты','Graphite':'Графит',
  'Project Hub…': 'Центр проектов…', 'Open Project…': 'Открыть проект…', 'New / Open Map…': 'Создать / открыть карту…',
  'Save': 'Сохранить', 'Save As…': 'Сохранить как…', 'Undo': 'Отменить', 'Redo': 'Повторить',
  'Duplicate': 'Дублировать', 'Delete': 'Удалить', 'Frame Selected': 'Показать выделенное', 'Frame All': 'Показать всё',
  'Align': 'Выравнивание', 'Preferences…': 'Настройки…', 'Find Window…': 'Найти окно…', 'Appearance': 'Оформление',
  'Light theme': 'Светлая тема', 'Dark theme': 'Тёмная тема', 'Workspaces': 'Рабочие области',
  'Command Palette…': 'Палитра команд…', 'Welcome Tour…': 'Знакомство со Studio…', 'Language': 'Язык',
  'Plugins': 'Плагины', 'Plugin Manager': 'Менеджер плагинов',
  'Editor settings': 'Настройки редактора', 'UI scale': 'Масштаб интерфейса', 'Reset scale to 100%': 'Сбросить масштаб до 100%',
  'Search or run…': 'Поиск и команды…',
  // Plugin Manager
  'Installed for this user across all projects': 'Устанавливаются для пользователя во все проекты',
  'Desktop Studio required': 'Нужна настольная Studio',
  'Open this panel in the desktop app to manage plugins.': 'Откройте эту панель в настольном приложении, чтобы управлять плагинами.',
  'Check for updates': 'Проверить обновления', 'Reload': 'Обновить',
  'Reading plugins…': 'Читаю плагины…', 'Checking the catalog…': 'Проверяю каталог…', 'Installing…': 'Устанавливаю…',
  'Updating…': 'Обновляю…', 'Removing…': 'Удаляю…', 'Plugin operation failed': 'Операция с плагином не удалась',
  'Install': 'Установить', 'Remove': 'Удалить', 'Cancel': 'Отмена', 'Confirm removal': 'Подтвердить удаление',
  'Installed': 'Установлен', 'Not installed': 'Не установлен', 'Update available': 'Есть обновление',
  'Restart required': 'Нужен перезапуск', 'Not available for this platform': 'Нет сборки для этой платформы',
  'Installed version': 'Установлена', 'Running': 'Запущена', 'Available': 'Доступна', 'Source': 'Источник', 'Requires': 'Требует',
  'Windows': 'Окна', 'HTML window': 'HTML-окно', 'Native code': 'Нативный код',
  'Restart Studio and any running MCP servers to apply the change.': 'Перезапустите Studio и запущенные MCP-серверы, чтобы применить изменения.',
  'Project files are kept.': 'Файлы проектов сохранятся.',
  'Not in the catalog': 'Нет в каталоге', 'In the catalog': 'В каталоге', 'Check installation': 'Проверьте установку',
  'No plugins in the catalog yet.': 'В каталоге пока нет плагинов.', 'No newer releases found.': 'Новых версий нет.',
  'Open': 'Открыть', 'Website': 'Сайт',
  'Enable': 'Включить', 'Disable': 'Выключить', 'Disabled': 'Выключен', 'Enabling…': 'Включаю…', 'Disabling…': 'Выключаю…',
  'Studio plugin': 'Плагин Studio', 'Access': 'Доступ', 'Permissions': 'Разрешения', 'none': 'нет',
  'Sandboxed': 'В песочнице', 'Full access': 'Полный доступ',
  'Plugin did not load': 'Плагин не загрузился',
  'Full access to Studio and this computer': 'Полный доступ к Studio и к этому компьютеру',
  'This plugin runs inside Studio and can change any window, project and file your user account can reach. Install it only if you trust its author.':
    'Плагин работает внутри Studio и может менять любые окна, проекты и файлы, доступные вашей учётной записи. Устанавливайте его, только если доверяете автору.',
  'Install anyway': 'Всё равно установить',
  'Search plugins': 'Поиск плагинов', 'Filter plugins': 'Фильтр плагинов', 'All': 'Все', 'Updates': 'Обновления',
  'No plugins match the search.': 'Ничего не найдено.', 'Select a plugin': 'Выберите плагин',
  'Its description, screenshots, versions and requirements open here.': 'Здесь откроются описание, скриншоты, версии и зависимости.',
  'All plugins': 'Все плагины', 'Preview': 'Предварительная версия', 'Release notes': 'Описание выпуска',
  'Version': 'Версия', 'Download size': 'Размер загрузки', 'Platform': 'Платформа', 'Any': 'Любая', 'License': 'Лицензия',
  'Dependencies': 'Зависимости', 'Required by': 'Нужен для', 'Nothing': 'Нет', 'Installs with it': 'Установится вместе с ним',
  'Try again': 'Попробовать снова', 'The plugin did not register this window.': 'Плагин не зарегистрировал это окно.',
  'Reload plugin': 'Перезагрузить плагин', 'Running now': 'Работает', 'Plugin is off': 'Плагин выключен',
  'Plugin did not start': 'Плагин не запустился', 'Plugin skipped': 'Плагин пропущен', 'Safe mode': 'Безопасный режим',
  'Safe mode: no plugin code runs in Studio windows until you turn it off.': 'Безопасный режим: код плагинов не запускается в окнах Studio, пока вы его не выключите.',
  'Author': 'Автор', 'Verified author': 'Подтверждённый автор', 'Signed by the author': 'Подписано автором', 'This build is not signed by its author, so Studio will refuse to install it with full access.': 'Эта сборка не подписана автором, поэтому Studio откажется ставить её с полным доступом.', 'The author is not verified.': 'Автор не подтверждён.',
  'Remove it first.': 'Сначала удалите его.', 'Remove or disable it first.': 'Сначала удалите или отключите его.',
  'Connecting to download': 'Подключение для загрузки',
  'Dev mode': 'Режим разработчика', 'Install from folder': 'Установить из папки', 'Reload from folder': 'Перезагрузить из папки',
  'Local': 'Локальный', 'Plugin folder (full path)': 'Папка плагина (полный путь)', 'Turn on Dev mode': 'Включить режим разработчика',
  'Dev mode: plugins install from a folder on this computer without the catalog, signatures or review, full-access ones included. Turn it on only for plugins you write or trust.':
    'Режим разработчика: плагины ставятся из папки на этом компьютере без каталога, подписи и проверки, в том числе с полным доступом. Включайте его только для своих плагинов или тех, которым доверяете.',
  'Turning Dev mode off disables plugins installed from a folder.': 'При выключении режима разработчика плагины из папки отключаются.',
  'Installed from a folder on this computer.': 'Установлен из папки на этом компьютере.',
  'Run sdk.py digest after editing, then reload.': 'После правок запустите sdk.py digest и перезагрузите.',
  'Installing from folder…': 'Установка из папки…', 'Reloading from folder…': 'Перезагрузка из папки…', 'Switching Dev mode…': 'Переключение режима разработчика…',
  'Enabled': 'Включён', 'Screenshots and videos': 'Скриншоты и видео', 'Previous': 'Назад', 'Next': 'Далее',
  'Preparing download…': 'Готовлю загрузку…', 'Downloading': 'Скачиваю', 'Installing': 'Устанавливаю',
  // Plugin windows
  'Loading plugin…': 'Загружаю плагин…', 'Plugin window unavailable': 'Окно плагина недоступно',
  'Open a project first': 'Сначала откройте проект',
  // Catalog window and asset packs
  'Installed packages': 'Установлено',
  'Apply environments to': 'Применять окружения к',
  'Catalog': 'Каталог',
  'Category': 'Категория',
  'Contents': 'Содержимое',
  'Every package of the project was restored from aiverse.lock.': 'Все пакеты проекта восстановлены из aiverse.lock.',
  'In this pack': 'В этом паке',
  'Installed asset packs': 'Установленные паки',
  'Installs to': 'Ставится в',
  'Licence': 'Лицензия',
  'Loading the catalog': 'Загружаю каталог',
  'Map': 'Карта',
  'Needs': 'Требует',
  'No project open': 'Проект не открыт',
  'No project': 'Нет проекта',
  'Nothing found.': 'Ничего не найдено.',
  'Open a project': 'Откройте проект',
  'Pack files are read-only. Editing makes a copy in the project; models and textures stay in the pack.': 'Файлы пака только для чтения. Правка создаёт копию в проекте; модели и текстуры остаются в паке.',
  'Packages are installed into the open project: its game.json lists them and aiverse.lock pins their files.': 'Пакеты ставятся в открытый проект: game.json их перечисляет, aiverse.lock фиксирует их файлы.',
  'Packages': 'Пакеты',
  'Project packages need attention': 'Пакетам проекта нужно внимание',
  'Remove anyway': 'Всё равно удалить',
  'Restore from aiverse.lock': 'Восстановить из aiverse.lock',
  'Search the catalog': 'Поиск по каталогу',
  'Search': 'Найти',
  'Search: rocks, terrain, characters…': 'Поиск: камни, terrain, персонажи…',
  'Size': 'Размер',
  'This package is fetched into the package cache by tools; it is not copied into projects.': 'Этот пакет загружается инструментами в кэш пакетов и не копируется в проекты.',
  'engine': 'движок',
  'files': 'файлов',
  'install': 'установить',
  'installed with it': 'ставится вместе с ним',
  'installed': 'установлен',
  'missing or changed files.': 'отсутствующие или изменённые файлы.',
  'removed': 'удалён',
  'with': 'с',
  'Add to project': 'Добавить в проект',
  'Add to rules': 'Добавить в правила',
  'Apply to map': 'Применить к карте',
  'Environments': 'Окружения',
  'Looks': 'Облики',
  'Make a copy': 'Сделать копию',
  'Materials': 'Материалы',
  'Models': 'Модели',
  'Prefabs': 'Префабы',
  'Scenes': 'Сцены',
  'Wardrobe': 'Гардероб',
  'Characters (VIVID)': 'Персонажи (VIVID)',
  'Textures': 'Текстуры',
  'Templates': 'Шаблоны',
  'Audio': 'Звук',
  'Effects': 'Эффекты',
  'Interface': 'Интерфейс',
  'Scripts': 'Скрипты',
  'Tools': 'Инструменты',
};

export function tr(locale: StudioLocale, text: string): string {
  return locale === 'ru' ? RU[text] ?? text : text;
}
