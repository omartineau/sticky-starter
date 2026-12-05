"""The provider contract. Validation runs before any data reaches a device."""
from pydantic import BaseModel, Field, model_validator


class Task(BaseModel):
    key: str = Field(min_length=1, max_length=200)
    title: str = Field(max_length=500)
    due: str | None = Field(default=None, max_length=40)
    late: bool = False
    importance: int = Field(default=0, ge=0, le=4)
    selected: bool = False
    done: bool = False


class Event(BaseModel):
    id: str = Field(min_length=1, max_length=200)
    title: str = Field(max_length=500)
    start: str = Field(max_length=40)
    end: str = Field(max_length=40)
    all_day: bool = False
    location: str | None = Field(default=None, max_length=500)
    calendar: str | None = Field(default=None, max_length=120)


class Note(BaseModel):
    key: str = Field(min_length=1, max_length=200)
    title: str = Field(max_length=500)
    text: str = Field(max_length=4000)
    updated: str = Field(max_length=40)


class Snapshot(BaseModel):
    tasks: list[Task] = Field(default_factory=list, max_length=100)
    events: list[Event] = Field(default_factory=list, max_length=100)
    notes: list[Note] = Field(default_factory=list, max_length=50)

    @model_validator(mode="after")
    def unique_keys(self):
        for items, field in ((self.tasks, "key"), (self.events, "id"), (self.notes, "key")):
            keys = [getattr(item, field) for item in items]
            if len(keys) != len(set(keys)):
                raise ValueError(f"Duplicate {field} in provider snapshot")
        return self
