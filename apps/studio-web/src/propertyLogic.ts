/** Pure field validation shared by all AI-authored Studio inspectors. */
export type PropertyType = 'text' | 'number' | 'boolean' | 'asset';
export interface FieldOption { label: string; value: string | number }
export interface FieldDescriptor {
  key: string;
  label: string;
  type: PropertyType;
  value: string | number | boolean;
  editable?: boolean;
  /** Override axis grouping, or opt out for independent numeric properties. */
  vector?: VectorAxis | false;
  min?: number;
  max?: number;
  step?: number;
  integer?: boolean;
  options?: FieldOption[];
  description?: string;
  /** Optional asset kinds accepted by reference-picker fields. */
  assetKinds?: Array<'image' | 'model' | 'audio' | 'code' | 'document'>;
  /** Real map entity reference, resolved from native-supplied options (never runtime ECS index). */
  entityReference?: boolean;
  reference?: 'mesh' | 'material';
  inherited?: boolean;
  fallbackMaterial?: string;
  /** Multi-selection: values differ between the selected objects (shown as "—"). */
  mixed?: boolean;
}
export type ParsedField = { ok: true; value: string | number | boolean } | { ok: false; error: string };

/** Never silently round, clamp or replace empty numeric input with zero. */
export function parseFieldDraft(field: FieldDescriptor, draft: string): ParsedField {
  if (field.editable === false) return { ok: false, error: 'Field is read-only' };
  if (field.type === 'boolean') return { ok: false, error: 'Boolean fields must use the checkbox control' };
  if (field.type === 'text' || field.type === 'asset') {
    if (field.options?.length && !field.options.some(option => option.value === draft)) {
      return { ok: false, error: 'Select an available option' };
    }
    return { ok: true, value: draft };
  }
  const text = draft.trim();
  if (text.length === 0) return { ok: false, error: 'Enter a number' };
  const value = Number(text);
  if (!Number.isFinite(value)) return { ok: false, error: 'Enter a finite number' };
  if (field.integer && !Number.isSafeInteger(value)) return { ok: false, error: 'Enter a whole number' };
  if (typeof field.min === 'number' && Number.isFinite(field.min) && value < field.min) {
    return { ok: false, error: `Minimum: ${field.min}` };
  }
  if (typeof field.max === 'number' && Number.isFinite(field.max) && value > field.max) {
    return { ok: false, error: `Maximum: ${field.max}` };
  }
  if (field.options?.length && !field.options.some(option => option.value === value)) {
    return { ok: false, error: 'Select an available option' };
  }
  return { ok: true, value };
}

export function validateBooleanChange(field: FieldDescriptor, checked: boolean): ParsedField {
  if (field.editable === false) return { ok: false, error: 'Field is read-only' };
  if (field.type !== 'boolean') return { ok: false, error: 'Expected a boolean field' };
  return { ok: true, value: checked };
}

export function isSameFieldValue(previous: string | number | boolean, next: string | number | boolean): boolean {
  return typeof previous === typeof next && previous === next;
}

export interface ScrubOptions { step?: number; min?: number; max?: number; integer?: boolean; fine?: boolean; snap?: number }
/**
 * Unity-style drag-to-scrub: value after dragging a label `dx` CSS pixels.
 * One pixel moves one step (default 0.1; ×0.1 with `fine`); `snap` rounds to that grid.
 * The result is clamped to min/max and printed to a sane precision.
 */
export function scrubValue(start: number, dx: number, options: ScrubOptions = {}): number {
  const step = options.step && options.step > 0 ? options.step : options.integer ? 1 : 0.1;
  let value = start + dx * step * (options.fine ? 0.1 : 1);
  if (options.snap && options.snap > 0) value = Math.round(value / options.snap) * options.snap;
  if (options.integer) value = Math.round(value);
  const decimals = Math.min(6, Math.max(0, -Math.floor(Math.log10(step * (options.fine ? 0.1 : 1)))));
  value = Number(value.toFixed(decimals));
  if (typeof options.min === 'number' && value < options.min) value = options.min;
  if (typeof options.max === 'number' && value > options.max) value = options.max;
  return value;
}

export type PropertyAxis = 'X' | 'Y' | 'Z' | 'W';
type VectorAxis = {label:string; axis:PropertyAxis};
export type PropertyRow =
  | {kind:'single';field:FieldDescriptor}
  | {kind:'vector';label:string;fields:{field:FieldDescriptor;axis:PropertyAxis}[]};

// Explicit descriptors may use any storage keys. Existing native descriptors
// use paired labels like "Size X", "Minimum Y" or "Face X (cells)".
function axisOf(field:FieldDescriptor):VectorAxis|undefined {
  if(field.type!=='number'||field.options?.length||field.entityReference||field.vector===false)return;
  if(field.vector)return field.vector;
  const match=/^(.+?)\s+([XYZW])(\s+\([^()]+\))?$/.exec(field.label);
  if(match)return {label:match[1]+(match[3]??''),axis:match[2] as PropertyAxis};
  // Generic document components can expose verbatim camelCase or snake_case keys.
  if(field.label!==field.key)return;
  const key=/^(.+?)(?:[._]([xyzw])|([XYZW]))$/.exec(field.key);
  if(key)return {label:key[1],axis:(key[2]??key[3]).toUpperCase() as PropertyAxis};
}

/** Group distinct axes at the first member, keeping scalar order and the actual field records. */
export function propertyRows(properties:readonly FieldDescriptor[]):PropertyRow[]{
  const groups=new Map<string,{field:FieldDescriptor;axis:PropertyAxis}[]>();
  const axes=properties.map(axisOf);
  axes.forEach((meta,i)=>{
    if(!meta)return;
    const group=groups.get(meta.label)??[];
    group.push({field:properties[i],axis:meta.axis});
    groups.set(meta.label,group);
  });
  const result:PropertyRow[]=[];
  const drawn=new Set<string>();
  properties.forEach((field,i)=>{
    const meta=axes[i];
    const fields=meta&&groups.get(meta.label);
    if(!meta||!fields||fields.length<2||new Set(fields.map(f=>f.axis)).size!==fields.length){
      result.push({kind:'single',field});return;
    }
    if(drawn.has(meta.label))return;
    drawn.add(meta.label);
    fields.sort((a,b)=>'XYZW'.indexOf(a.axis)-'XYZW'.indexOf(b.axis));
    result.push({kind:'vector',label:meta.label,fields});
  });
  return result;
}
