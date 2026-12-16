import { useEffect, useState } from 'react';
import { invoke } from '../bridge';
import { useLocale } from '../locale';
import { migrationRequest } from '../projectMigration';
import type { ProjectMigrationReport, StudioSnapshot } from '../types';
import { StudioAlert, StudioButton, StudioCheckbox, StudioDialog, StudioPanel, StudioSection } from '../ui';
import './ProjectMigration.css';

const message = (error: unknown) => error instanceof Error ? error.message : String(error);

export default function ProjectMigration({ name, project, lifetime, blocked, onClose, onOpened }: {
  name: string; project: string; lifetime: string; blocked: boolean;
  onClose: () => void; onOpened: (snapshot: StudioSnapshot) => void;
}) {
  const ru = useLocale() === 'ru';
  const title = ru ? 'Обновить формат проекта' : 'Migrate project';
  const [preview, setPreview] = useState<ProjectMigrationReport | null>(null);
  const [error, setError] = useState('');
  const [confirmed, setConfirmed] = useState(false);
  const [applying, setApplying] = useState(false);
  const [revision, setRevision] = useState(0);
  useEffect(() => {
    let active = true;
    invoke('studio.projectMigration', {expectedProject: project, expectedLifetime: lifetime})
      .then(report => { if (active) setPreview(report); })
      .catch(reason => { if (active) setError(message(reason)); });
    return () => { active = false; };
  }, [project, lifetime, revision]);

  const request = migrationRequest({expectedProject: project, expectedLifetime: lifetime}, preview, confirmed, blocked);
  function refresh() {
    setConfirmed(false);
    setPreview(null);
    setError('');
    setRevision(n => n + 1);
  }
  async function apply() {
    if (!request || applying) return;
    setApplying(true);
    try {
      const result = await invoke('studio.projectMigrationApply', request);
      if (result.snapshot) onOpened(result.snapshot);
      else refresh();
    } catch (reason) {
      setError(message(reason));
      setConfirmed(false);
      setPreview(null);
    } finally { setApplying(false); }
  }
  return <StudioDialog className="project-migration" label={title} onDismiss={() => { if (!applying) onClose(); }}>
    <StudioPanel title={title} subtitle={name} footer={<>
      <StudioButton data-dialog-autofocus disabled={applying} onClick={onClose}>{ru ? 'Позже' : 'Later'}</StudioButton>
      <StudioButton disabled={applying || (!preview && !error)} onClick={refresh}>
        {ru ? 'Проверить заново' : 'Review again'}
      </StudioButton>
      <StudioButton variant="primary" loading={applying} disabled={!request} onClick={() => void apply()}>
        {ru ? 'Обновить и открыть' : 'Apply and reopen'}
      </StudioButton>
    </>}>
      <div className="au-stack">
        {error && <StudioAlert tone="danger">{error}</StudioAlert>}
        {!preview && !error && <StudioAlert>{ru ? 'Проверяем файлы…' : 'Checking files…'}</StudioAlert>}
        {preview && <>
          <StudioSection title={(ru ? 'Формат ' : 'Format ') + preview.fromFormat + ' → ' + preview.toFormat}>
            {preview.changes.map(({file, what}, index) => <p key={index}><strong>{file}</strong> · {what}</p>)}
          </StudioSection>
          {preview.notices.map((notice, i) => <StudioAlert key={i} tone="warning">{notice}</StudioAlert>)}
          {preview.errors.map((reason, i) => <StudioAlert key={i} tone="danger">{reason}</StudioAlert>)}
          {blocked && <StudioAlert tone="warning">{ru ? 'Сохраните изменения и остановите игру. Откройте проверку через меню «Файл».'
            : 'Save your changes and stop play. Reopen this preview from the File menu.'}</StudioAlert>}
          {preview.ticket && <StudioCheckbox disabled={applying || blocked} checked={confirmed}
            onChange={event => setConfirmed(event.target.checked)}
            label={ru ? 'У меня есть резервная копия. Подтверждаю запись изменений в файлы проекта.'
              : 'I have a backup and approve writing these changes to the project files.'}/>}
        </>}
      </div>
    </StudioPanel>
  </StudioDialog>;
}
