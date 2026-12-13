import PropertyField from './PropertyField';
import type {PropertyRow} from '../propertyLogic';

/** All component vectors share the standard numeric editor, including mixed and read-only values. */
export default function PropertyVector({row,disabled,onChange}:{
  row:Extract<PropertyRow,{kind:'vector'}>;
  disabled:boolean;
  onChange:(key:string,value:string|number|boolean)=>void;
}){
  return <div className="insp-row insp-row--vector"
    title={row.fields.map(({field})=>field.description).filter(Boolean).join('\n')||undefined}>
    <span className="insp-row__label">{row.label}</span>
    <div className="insp-vector" role="group" aria-label={row.label}>
      {row.fields.map(({field,axis})=><PropertyField key={field.key} variant="axis"
        property={{...field,label:axis,description:undefined}}
        disabled={disabled||field.editable===false} onChange={value=>onChange(field.key,value)}/>)}
    </div>
  </div>;
}
